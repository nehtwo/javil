# RNNoise 0.2 (run-time part)

From https://github.com/xiph/rnnoise/releases/tag/v0.2, `rnnoise-0.2.tar.gz`, SHA-256
`90fce4b00b9ff24c08dbfe31b82ffd43bae383d85c5535676d28b0a2b11c0d37`. BSD licence, see `COPYING`.

Only the files needed to run the filter are here. Differences from the release:

- `src/denoise.c`: `rnnoise_model_from_buffer` also sets `model->file = NULL`. It was left uninitialised, so
  `rnnoise_model_free` could close a garbage pointer.
- `src/rnnoise_data.c`: the weights are cut out; `init_rnnoise` is unchanged. The same weights are in
  `res/rnnoise.bin`, written by the release's `src/write_weights.c` (built with `DUMP_BINARY_WEIGHTS`, its output
  opened with `"wb"`).

Built with `USE_WEIGHTS_FILE` and `__SSE2__` only: the code every x64 processor can run, with no choice at run time.
