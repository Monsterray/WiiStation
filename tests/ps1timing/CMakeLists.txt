# PS1 timing test disc on PSn00bSDK; build with build.sh
cmake_minimum_required(VERSION 3.21)
project(ps1time LANGUAGES C ASM VERSION 1.0.0)

psn00bsdk_add_executable(ps1time GPREL main.c cd.c qr.c)
set_target_properties(ps1time PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
target_include_directories(ps1time SYSTEM PRIVATE ${PSN00BSDK_INCLUDE})
target_compile_options(ps1time PRIVATE -Wall -Wextra -Wshadow)
psn00bsdk_add_cd_image(iso ps1time iso.xml DEPENDS ps1time system.cnf)
