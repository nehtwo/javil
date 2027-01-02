cmake_minimum_required(VERSION 3.25)
project(javil LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)

add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive->" "$<$<COMPILE_LANGUAGE:C,CXX>:/utf-8>")
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINRT_NO_SOURCE_LOCATION)

# Explicit source list: later tasks append to it.
set(JAVIL_CORE_SOURCES
  src/core/os.cpp
  src/core/theme.cpp
  src/core/dither.cpp
  src/core/hotkey.cpp
  src/core/hotkey_catch.cpp
  src/core/mic_meter.cpp
  src/core/settings.cpp
  src/core/resolution.cpp
  src/core/camera_logic.cpp
  src/core/fmp4.cpp
  src/core/picture_times.cpp
  src/core/session_index.cpp
  src/core/session_spans.cpp
  src/core/session_files.cpp
  src/core/moments.cpp
  src/core/own_box.cpp
  src/core/track_names.cpp
  src/core/sound_groups.cpp
  src/core/replay_ring.cpp
  src/core/replay_logic.cpp
  src/core/replay_buffer.cpp
  src/core/game_detect.cpp
  src/core/failure_log.cpp
  src/core/replay_watch.cpp
  src/core/format.cpp
  src/core/bar_zoom.cpp
  src/core/clip_list.cpp
  src/core/shot_list.cpp
  src/core/clip_play.cpp
  src/core/clip_edit.cpp
  src/core/pixelart.cpp
  src/core/symbols.cpp
  src/core/fools.cpp
  src/core/tray_logic.cpp
  src/core/hotkey_registry.cpp
  src/core/widgets_logic.cpp
  src/core/settings_model.cpp
  src/core/panel_layout.cpp
  src/core/panel_ctl.cpp
  src/core/selection.cpp
  src/core/picker_logic.cpp
  src/core/video_logic.cpp
  src/core/audio_mix.cpp
  src/core/mic_denoise.cpp
  src/core/mic_spectrum.cpp
  src/core/sounds.cpp
  src/core/session_logic.cpp
  src/core/art_motion.cpp
  src/core/capture_state.cpp
  src/core/cover.cpp
  src/core/backdrop.cpp
  src/core/wordmark.cpp
  src/core/gabriel.cpp
  src/core/intro_logic.cpp
  src/core/intro_plates.cpp
  src/core/pixel_font.cpp
  src/core/shot_model.cpp
  src/core/annotator.cpp
  src/core/shot_toolbar.cpp
  src/core/toolbar_art.cpp
  src/core/gif_logic.cpp
  src/core/client_crop.cpp
)

# RNNoise, NOISE SUPPRESSION's second choice: the SSE2 code every x64 processor runs. Its weights are res/rnnoise.bin.
set(RNNOISE_DIR ${CMAKE_SOURCE_DIR}/third_party/rnnoise)
add_library(rnnoise STATIC
  ${RNNOISE_DIR}/src/denoise.c
  ${RNNOISE_DIR}/src/rnn.c
  ${RNNOISE_DIR}/src/pitch.c
  ${RNNOISE_DIR}/src/kiss_fft.c
  ${RNNOISE_DIR}/src/celt_lpc.c
  ${RNNOISE_DIR}/src/nnet.c
  ${RNNOISE_DIR}/src/nnet_default.c
  ${RNNOISE_DIR}/src/parse_lpcnet_weights.c
  ${RNNOISE_DIR}/src/rnnoise_data.c
  ${RNNOISE_DIR}/src/rnnoise_tables.c)
target_include_directories(rnnoise PUBLIC ${RNNOISE_DIR}/include PRIVATE ${RNNOISE_DIR}/src)
target_compile_definitions(rnnoise PRIVATE USE_WEIGHTS_FILE __SSE2__ _CRT_SECURE_NO_WARNINGS)
target_compile_options(rnnoise PRIVATE /w)

add_library(javil_core STATIC ${JAVIL_CORE_SOURCES})
target_include_directories(javil_core PUBLIC src)
target_link_libraries(javil_core PRIVATE rnnoise)
set(JAVIL_RNNOISE_BIN ${CMAKE_SOURCE_DIR}/res/rnnoise.bin)
set(JAVIL_DPDFNET_ONNX ${CMAKE_SOURCE_DIR}/res/dpdfnet.onnx)

add_executable(javil_probe tools/probe.cpp)
target_link_libraries(javil_probe PRIVATE mfplat mfreadwrite mfuuid ole32 windowscodecs)

# Manual check of the replay ring byte stream (synthetic frames only); not shipped.
add_executable(javil_replay_probe tools/replay_probe.cpp src/replay/ring_stream.cpp src/replay/joiner.cpp
  src/recorder/encoder.cpp)
target_link_libraries(javil_replay_probe PRIVATE javil_core d3d11 mf mfplat mfreadwrite mfuuid ole32 runtimeobject)

# Writes, cuts, breaks and repairs session files made of synthetic frames and tones; not shipped.
add_executable(javil_session_probe tools/session_probe.cpp src/replay/session_writer.cpp src/replay/session_recorder.cpp
  src/replay/ring_stream.cpp src/recorder/encoder.cpp src/media/mf_start.cpp src/clips/clip_reader.cpp)
target_link_libraries(javil_session_probe PRIVATE javil_core d3d11 mf mfplat mfreadwrite mfuuid ole32 runtimeobject)

# Makes test clips (synthetic pictures and sounds) and checks the clip player on them; not shipped.
add_executable(javil_clip_probe tools/clip_probe.cpp src/media/mf_start.cpp src/clips/clip_reader.cpp
  src/clips/clip_pictures.cpp src/clips/clip_player.cpp src/clips/clip_export.cpp)
target_link_libraries(javil_clip_probe PRIVATE javil_core d3d11 mfplat mfreadwrite mfuuid ole32 winmm)

# NOISE SUPPRESSION over a .wav file, for comparing and timing it; not shipped.
add_executable(javil_denoise_probe tools/denoise_probe.cpp src/media/mic_dpdfnet.cpp)
target_link_libraries(javil_denoise_probe PRIVATE javil_core ole32 oleaut32 runtimeobject)
target_compile_definitions(javil_denoise_probe PRIVATE JAVIL_RNNOISE_BIN="${JAVIL_RNNOISE_BIN}"
  JAVIL_DPDFNET_ONNX="${JAVIL_DPDFNET_ONNX}")

add_executable(javil_icongen tools/icongen.cpp)
target_link_libraries(javil_icongen PRIVATE javil_core)

set(JAVIL_ICO ${CMAKE_BINARY_DIR}/javil.ico)
add_custom_command(OUTPUT ${JAVIL_ICO}
  COMMAND javil_icongen ${JAVIL_ICO}
  DEPENDS javil_icongen
  COMMENT "Generating javil.ico")
add_custom_target(javil_ico DEPENDS ${JAVIL_ICO})

# Heavy DLLs the tray process must never load (d3d11.dll, mfplat.dll, ...). Later tasks append the DLLs they import.
# /DELAYLOAD of a DLL that is not imported gives LNK4199, so list only what `dumpbin /imports` shows.
set(JAVIL_DELAYLOAD_DLLS d2d1.dll dwrite.dll dxgi.dll dwmapi.dll d3d11.dll mf.dll mfplat.dll mfreadwrite.dll
  oleaut32.dll mmdevapi.dll winmm.dll shcore.dll comdlg32.dll shlwapi.dll cabinet.dll
  api-ms-win-core-winrt-l1-1-0.dll api-ms-win-core-winrt-error-l1-1-1.dll)
# windowscodecs.dll is reached only through CoCreateInstance (no import to delay-load); only Gfx creates the WIC factory.

add_executable(javil WIN32
  src/main.cpp
  src/tray/tray_app.cpp
  src/tray/tray_icon.cpp
  src/tray/autostart.cpp
  src/tray/game_watch.cpp
  src/ui/gfx.cpp
  src/ui/widgets.cpp
  src/ui/window_sight.cpp
  src/ui/panel_widgets.cpp
  src/ui/sound_player.cpp
  src/ui/render_test.cpp
  src/settings_app/settings_window.cpp
  src/settings_app/backdrop_art.cpp
  src/settings_app/clips_pane.cpp
  src/settings_app/clips_view.cpp
  src/settings_app/picture_cell.cpp
  src/settings_app/shots_pane.cpp
  src/settings_app/shots_view.cpp
  src/settings_app/panel_view.cpp
  src/settings_app/audio_apps.cpp
  src/settings_app/mic_test.cpp
  src/settings_app/intro_view.cpp
  src/settings_app/intro_window.cpp
  src/shot/shot_capture.cpp
  src/shot/shot_render.cpp
  src/shot/shot_ui.cpp
  src/shot/shot_output.cpp
  src/shot/shot_read.cpp
  src/shot/shot_window.cpp
  src/shot/gif_capture.cpp
  src/shot/gif_clip.cpp
  src/shot/gif_encode.cpp
  src/recorder/recorder_main.cpp
  src/recorder/session_ui.cpp
  src/recorder/camera_window.cpp
  src/recorder/live_draw.cpp
  src/recorder/monitors.cpp
  src/recorder/window_rect.cpp
  src/recorder/overlay.cpp
  src/recorder/capture.cpp
  src/recorder/compositor.cpp
  src/recorder/encoder.cpp
  src/recorder/video_session.cpp
  src/recorder/audio_capture.cpp
  src/replay/ring_stream.cpp
  src/replay/joiner.cpp
  src/replay/session_writer.cpp
  src/replay/session_recorder.cpp
  src/replay/replay_main.cpp
  src/media/audio_devices.cpp
  src/media/mic_model.cpp
  src/media/mic_dpdfnet.cpp
  src/media/camera.cpp
  src/media/mf_start.cpp
  src/clips/clip_reader.cpp
  src/clips/clip_pictures.cpp
  src/clips/clip_player.cpp
  src/clips/clip_delete.cpp
  src/clips/clip_export.cpp
  src/clips/export_main.cpp
  src/clips/export_watch.cpp
  res/javil.manifest
  res/javil.rc)
# runtimeobject, not windowsapp: windowsapp.lib would also re-route kernel32/user32 imports through api-set DLLs.
# C++/WinRT needs RoGetActivationFactory and RoOriginateLanguageException from it, and oleaut32 for error info.
target_link_libraries(javil PRIVATE javil_core imm32 d2d1 dwrite dxgi dwmapi ole32 uuid
  d3d11 mf mfplat mfreadwrite mfuuid runtimeobject mmdevapi winmm shcore comdlg32 shlwapi cabinet wtsapi32)
if(JAVIL_DELAYLOAD_DLLS)
  foreach(dll IN LISTS JAVIL_DELAYLOAD_DLLS)
    target_link_options(javil PRIVATE /DELAYLOAD:${dll})
  endforeach()
  target_link_libraries(javil PRIVATE delayimp.lib)
endif()
# 0x800 = LOAD_LIBRARY_SEARCH_SYSTEM32: the loader resolves javil.exe's own imports from System32, never from the
# folder the portable exe sits in. main.cpp's SetDefaultDllDirectories covers delay-loads and LoadLibrary.
target_link_options(javil PRIVATE /DEPENDENTLOADFLAG:0x800)
target_include_directories(javil PRIVATE ${CMAKE_BINARY_DIR})  # lets rc.exe find javil.ico
set_source_files_properties(res/javil.rc PROPERTIES OBJECT_DEPENDS "${JAVIL_ICO};${CMAKE_SOURCE_DIR}/res/backdrop.bin;${CMAKE_SOURCE_DIR}/res/dust.bin;${CMAKE_SOURCE_DIR}/res/fools.bin;${CMAKE_SOURCE_DIR}/res/fonts/DepartureMono-Regular.otf;${JAVIL_RNNOISE_BIN};${JAVIL_DPDFNET_ONNX}")
add_dependencies(javil javil_ico)

set(JAVIL_TEST_SOURCES
  tests/test_main.cpp
  tests/test_os.cpp
  tests/test_theme.cpp
  tests/test_hotkey.cpp
  tests/test_hotkey_catch.cpp
  tests/test_settings.cpp
  tests/test_resolution.cpp
  tests/test_camera_logic.cpp
  tests/test_fmp4.cpp
  tests/test_picture_times.cpp
  tests/test_session_index.cpp
  tests/test_session_spans.cpp
  tests/test_session_files.cpp
  tests/test_bar_zoom.cpp
  tests/test_moments.cpp
  tests/test_track_names.cpp
  tests/test_sound_groups.cpp
  tests/test_replay_ring.cpp
  tests/test_replay_logic.cpp
  tests/test_replay_buffer.cpp
  tests/test_game_detect.cpp
  tests/test_failure_log.cpp
  tests/test_replay_watch.cpp
  tests/test_format.cpp
  tests/test_clip_list.cpp
  tests/test_shot_list.cpp
  tests/test_shot_read.cpp
  tests/test_shot_output.cpp
  tests/test_clip_play.cpp
  tests/test_clip_edit.cpp
  tests/test_pixelart.cpp
  tests/test_symbols.cpp
  tests/test_fools.cpp
  tests/test_toolbar_art.cpp
  tests/test_tray_logic.cpp
  tests/test_hotkey_registry.cpp
  tests/test_widgets.cpp
  tests/test_settings_model.cpp
  tests/test_panel_layout.cpp
  tests/test_panel_ctl.cpp
  tests/test_selection.cpp
  tests/test_picker_logic.cpp
  tests/test_video_logic.cpp
  tests/test_audio_mix.cpp
  tests/test_sounds.cpp
  tests/test_session_logic.cpp
  tests/test_art_motion.cpp
  tests/test_capture_state.cpp
  tests/test_cover.cpp
  tests/test_backdrop.cpp
  tests/test_wordmark.cpp
  tests/test_gabriel.cpp
  tests/test_intro_logic.cpp
  tests/test_intro_plates.cpp
  tests/test_shot_model.cpp
  tests/test_annotator.cpp
  tests/test_shot_toolbar.cpp
  tests/test_gif_logic.cpp
  tests/test_mic_meter.cpp
  tests/test_mic_denoise.cpp
  tests/test_client_crop.cpp
)

add_executable(javil_tests ${JAVIL_TEST_SOURCES} src/media/mic_dpdfnet.cpp src/shot/shot_read.cpp
  src/shot/shot_output.cpp src/ui/gfx.cpp)
target_include_directories(javil_tests PRIVATE tests)
target_link_libraries(javil_tests PRIVATE javil_core ole32 oleaut32 runtimeobject comdlg32 shlwapi
  d2d1 dwrite d3d11 dxgi dwmapi uuid)
target_compile_definitions(javil_tests PRIVATE JAVIL_RNNOISE_BIN="${JAVIL_RNNOISE_BIN}"
  JAVIL_DPDFNET_ONNX="${JAVIL_DPDFNET_ONNX}")
