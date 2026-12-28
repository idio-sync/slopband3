# AMD FidelityFX Super Resolution 1

`ffx_a.h` and `ffx_fsr1.h` from AMD's
[FidelityFX-FSR](https://github.com/GPUOpen-Effects/FidelityFX-FSR) at commit
`a21ffb8f6c13233ba336352bdff293894c706575`, unchanged, under the MIT
license in [LICENSE.txt](LICENSE.txt). `../fsr.hlsl` includes them for
`native_fsr`'s EASU and RCAS passes; `tools/shaders/build_shaders.py` compiles
it with dxc's `-HV 2018`, as the headers are HLSL 2018.
