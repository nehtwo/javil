# DPDFNet (model only)

`res/dpdfnet.onnx` is `onnx/dpdfnet2_48khz_hr.onnx` from https://huggingface.co/Ceva-IP/DPDFNet, unchanged, SHA-256
`7f0575a5cec0ba4ffd8f8bd657e06d007e4ccdd955d76faab922b9d3291dc14b`. Apache License 2.0, see `LICENSE`.

Project: https://github.com/ceva-ip/DPDFNet. Paper: https://arxiv.org/abs/2512.16420.

None of its code is here. `src/core/mic_spectrum.cpp` and `src/media/mic_dpdfnet.cpp` are javil's own, and follow the
project's `package/src/dpdfnet/stream.py`: a 960-sample Vorbis window, a 480-sample hop, and the starting state from
the model's metadata.
