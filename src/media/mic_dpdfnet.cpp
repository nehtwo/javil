#include "media/mic_dpdfnet.h"

#include <windows.h>
#include <unknwn.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.AI.MachineLearning.h>

#include <windows.ai.machinelearning.native.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/failure_log.h"
#include "core/format.h"
#include "core/mic_spectrum.h"

namespace ml = winrt::Windows::AI::MachineLearning;
namespace streams = winrt::Windows::Storage::Streams;

namespace javil {
namespace {

static_assert(kSpectrumHop == kDenoiseBlock);
constexpr int kModelDelay = 4 * kDenoiseBlock;  // the model looks that far ahead
constexpr int kWarmUp = 10;                     // blocks run before the first real one: the engine's first is slow
constexpr double kMaxBlockMs = 5.0;             // half of what a block lasts

// The numbers in a tensor's own memory.
float* numbers(const ml::TensorFloat& t, size_t expected) {
  const auto ref = t.CreateReference();
  if (ref.Capacity() != expected * sizeof(float)) throw winrt::hresult_error(E_UNEXPECTED);
  return reinterpret_cast<float*>(ref.data());
}

std::vector<float> parse_numbers(std::wstring_view s) {
  std::vector<float> v;
  while (!s.empty()) {
    const size_t end = std::min(s.find(L','), s.size());
    v.push_back(std::wcstof(std::wstring(s.substr(0, end)).c_str(), nullptr));
    s.remove_prefix(std::min(end + 1, s.size()));
  }
  return v;
}

struct Filter {
  ml::LearningModelSession session{nullptr};
  // The model keeps no state of its own: it takes the state of the block before and gives the next. Two bindings take
  // turns, each reading the tensor the other one writes.
  std::array<ml::LearningModelBinding, 2> bindings{nullptr, nullptr};
  ml::TensorFloat in{nullptr}, out{nullptr};
  std::array<ml::TensorFloat, 2> state{nullptr, nullptr};
  size_t state_size = 0, turn = 0;
  std::vector<float> first_state;
  MicSpectrum spectrum;
  std::array<float, size_t(kSpectrumBins) * 2> bins{};
  bool failed = false;

  Filter(const void* model, size_t bytes) {
    // Through WinRT alone: shcore's stream functions would load that DLL into the idle tray too.
    streams::InMemoryRandomAccessStream stream;
    streams::DataWriter writer(stream);
    const auto* first = static_cast<const uint8_t*>(model);
    writer.WriteBytes(winrt::array_view<const uint8_t>(first, first + bytes));
    writer.StoreAsync().get();
    writer.DetachStream();
    stream.Seek(0);
    const auto loaded = ml::LearningModel::LoadFromStream(streams::RandomAccessStreamReference::CreateFromStream(stream));

    const auto meta = loaded.Metadata();
    state_size = size_t(std::stoul(std::wstring(meta.Lookup(L"state_size"))));
    for (const wchar_t* key : {L"erb_norm_init", L"spec_norm_init"}) {
      const std::vector<float> part = parse_numbers(meta.Lookup(key));
      first_state.insert(first_state.end(), part.begin(), part.end());
    }
    if (first_state.size() > state_size) throw winrt::hresult_error(E_UNEXPECTED);
    first_state.resize(state_size, 0.0f);

    ml::LearningModelSessionOptions options;
    options.CloseModelOnSessionCreation(true);
    if (const auto native = options.try_as<ILearningModelSessionOptionsNative>())
      native->SetIntraOpNumThreadsOverride(1);  // the caller's thread does it all; more threads only wait for each other
    session = ml::LearningModelSession(loaded, ml::LearningModelDevice(ml::LearningModelDeviceKind::Cpu), options);

    in = ml::TensorFloat::Create({1, 1, kSpectrumBins, 2});
    out = ml::TensorFloat::Create({1, 1, kSpectrumBins, 2});
    for (auto& s : state) s = ml::TensorFloat::Create({int64_t(state_size)});
    // A tensor has no memory to bind before it is first looked at.
    std::fill_n(numbers(in, bins.size()), bins.size(), 0.0f);
    std::fill_n(numbers(out, bins.size()), bins.size(), 0.0f);
    std::fill_n(numbers(state[1], state_size), state_size, 0.0f);
    restart();
    for (size_t i = 0; i < 2; ++i) {
      bindings[i] = ml::LearningModelBinding(session);
      bindings[i].Bind(L"spec", in);
      bindings[i].Bind(L"state_in", state[i]);
      bindings[i].Bind(L"spec_e", out);
      bindings[i].Bind(L"state_out", state[1 - i]);
    }
  }

  void restart() {
    turn = 0;
    std::copy(first_state.begin(), first_state.end(), numbers(state[0], state_size));
  }

  void run_model() {
    std::copy(bins.begin(), bins.end(), numbers(in, bins.size()));
    session.Evaluate(bindings[turn], L"");
    turn = 1 - turn;
    const float* clean = numbers(out, bins.size());
    std::copy(clean, clean + bins.size(), bins.begin());
  }

  // Never throws: it runs on the recording's microphone thread.
  void block(float* to, const float* from) noexcept {
    spectrum.analyse(from, bins.data());
    if (!failed) {
      try {
        run_model();
      } catch (...) {
        failed = true;  // the voice goes on unfiltered (and kModelDelay early) rather than not at all
        log_failure(L"sound: the noise filter stopped, the microphone is recorded as it is");
      }
    }
    spectrum.synthesise(bins.data(), to);
  }

  // The fastest of a few blocks, in ms: a busy moment does not make the processor look slow.
  double warm_up() {
    double best = 1e9;
    for (int i = 0; i < kWarmUp; ++i) {
      const auto from = std::chrono::steady_clock::now();
      run_model();
      best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    }
    bins.fill(0.0f);
    restart();
    return best;
  }
};

}  // namespace

Denoiser make_dpdfnet(const void* model, size_t bytes) {
  if (!model || bytes == 0 || bytes > size_t(UINT_MAX)) return {};
  try {
    auto f = std::make_shared<Filter>(model, bytes);
    if (f->warm_up() > kMaxBlockMs) return {};
    return {[f](float* out, const float* in) { f->block(out, in); }, kSpectrumHop + kModelDelay};
  } catch (...) {  // e.g. a Windows whose engine is older than the model
    return {};
  }
}

}  // namespace javil
