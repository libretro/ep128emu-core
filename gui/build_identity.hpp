// Shared, source-identical platform identity for the current unified release builds.
#ifndef EP128EMU_BUILD_IDENTITY_HPP
#define EP128EMU_BUILD_IDENTITY_HPP
#define EP128EMU_BASE_VERSION "2.2.4"
#if defined(EP128EMU_PRIVATE_TRIAL_ID)
// Present only in opt-in private tester builds, never in a public release.
// Stringify the identifier to avoid shell/compiler argument quote stripping.
# define EP128EMU_TRIAL_ID_STR_1(x) #x
# define EP128EMU_TRIAL_ID_STR(x) EP128EMU_TRIAL_ID_STR_1(x)
# define EP128EMU_CUSTOM_VERSION EP128EMU_BASE_VERSION " / TEST " EP128EMU_TRIAL_ID_STR(EP128EMU_PRIVATE_TRIAL_ID)
#else
# define EP128EMU_CUSTOM_VERSION EP128EMU_BASE_VERSION
#endif
#if defined(_WIN64) || defined(__MINGW64__)
# define EP128EMU_BUILD_PLATFORM "Windows x64"
#elif defined(_WIN32) || defined(WIN32) || defined(__MINGW32__)
# define EP128EMU_BUILD_PLATFORM "Windows x86 (Windows 7 compatible)"
#elif defined(__APPLE__) && defined(EP128EMU_MACOS_UNIVERSAL_BUILD)
# define EP128EMU_BUILD_PLATFORM "macOS Universal (ARM64 + Intel)"
#elif defined(__APPLE__) && defined(__aarch64__)
# define EP128EMU_BUILD_PLATFORM "macOS ARM64"
#elif defined(__APPLE__) && defined(__x86_64__)
# define EP128EMU_BUILD_PLATFORM "macOS Intel"
#elif defined(__linux__) && defined(__x86_64__)
# define EP128EMU_BUILD_PLATFORM "Linux x86_64"
#else
# define EP128EMU_BUILD_PLATFORM "Other"
#endif
#define EP128EMU_CUSTOM_AUTHOR "Attila Galgóczy"
#define EP128EMU_CUSTOM_ABOUT_LINE "Custom build: " EP128EMU_BUILD_PLATFORM " - (c) 2026 " EP128EMU_CUSTOM_AUTHOR "\n"
#endif
