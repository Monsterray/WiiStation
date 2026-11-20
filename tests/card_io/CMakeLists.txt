# card_io: a PS-X EXE that records what the BIOS card file calls do (see card_io.c).
# Build: bash build.sh  (needs PSn00bSDK, see C:/projects/padtest/build.sh)
cmake_minimum_required(VERSION 3.21)
project(card_io LANGUAGES C ASM VERSION 1.0.0)
psn00bsdk_add_executable(card_io GPREL card_io.c)
target_compile_options(card_io PRIVATE -Wall -Wextra)
