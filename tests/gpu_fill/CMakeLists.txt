# gpu_fill: where a GP0 02 fill reaches the picture (tests/gpu_fill/README in run.sh).
# Build with run.sh (PSn00bSDK at C:\PSn00bSDK, as for PadTest DX).
cmake_minimum_required(VERSION 3.21)
project(gpu_fill LANGUAGES C ASM VERSION 1.0.0 DESCRIPTION "GP0 02 fill placement test")
psn00bsdk_add_executable(gpu_fill GPREL fill_test.c)
