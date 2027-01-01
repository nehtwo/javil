#include "clips/clip_delete.h"

#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>

using Microsoft::WRL::ComPtr;

namespace javil {
namespace {

// Stops the delete when the item would not go to the Recycle Bin, and sees where it went.
class Watch : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                                  IFileOperationProgressSink> {
 public:
  bool no_bin = false, recycled = false;

  STDMETHODIMP PreDeleteItem(DWORD flags, IShellItem*) override {
    if (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) return S_OK;
    no_bin = true;
    return E_ABORT;
  }
  STDMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT hr, IShellItem* now) override {
    recycled = SUCCEEDED(hr) && now != nullptr;
    return S_OK;
  }
  STDMETHODIMP StartOperations() override { return S_OK; }
  STDMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
  STDMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
  STDMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
  STDMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
  STDMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
  STDMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
  STDMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
  STDMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
  STDMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
  STDMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
  STDMETHODIMP ResetTimer() override { return S_OK; }
  STDMETHODIMP PauseTimer() override { return S_OK; }
  STDMETHODIMP ResumeTimer() override { return S_OK; }
};

}  // namespace

Deleted recycle_clip(const std::wstring& path, HWND owner) {
  ComPtr<IFileOperation> op;
  ComPtr<IShellItem> item;
  const ComPtr<Watch> watch = Microsoft::WRL::Make<Watch>();
  if (!watch || FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op))) ||
      FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))))
    return Deleted::Failed;
  // FOF_WANTNUKEWARNING: Windows itself asks before it deletes a file for good that is too large for the bin.
  if (FAILED(op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_SILENT |
                                   FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE)) ||
      FAILED(op->SetOwnerWindow(owner)) || FAILED(op->DeleteItem(item.Get(), watch.Get())))
    return Deleted::Failed;
  op->PerformOperations();
  if (watch->no_bin) return Deleted::NoBin;
  if (watch->recycled) return Deleted::Yes;
  // Gone, but not into the bin: only after Windows' own warning was answered with yes.
  return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES ? Deleted::Yes : Deleted::Failed;
}

}  // namespace javil
