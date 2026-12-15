# Third-party dependencies.
# fbdtemme/bencode and the three libraries it requires (fmt, gsl-lite, expected-lite).
# Installed from Ubuntu packages:
# OpenSSL (libssl-dev) and libcurl (libcurl4-openssl-dev).

include(FetchContent)

# fbdtemme/bencode calls find_package(fmt / gsl-lite / expected-lite CONFIG REQUIRED).
# OVERRIDE_FIND_PACKAGE makes those calls pick up the copies downloaded here.
FetchContent_Declare(fmt
    GIT_REPOSITORY https://github.com/fmtlib/fmt.git
    GIT_TAG        9.1.0
    GIT_SHALLOW    TRUE
    SYSTEM
    OVERRIDE_FIND_PACKAGE
)
FetchContent_Declare(gsl-lite
    GIT_REPOSITORY https://github.com/gsl-lite/gsl-lite.git
    GIT_TAG        v0.41.0
    GIT_SHALLOW    TRUE
    SYSTEM
    OVERRIDE_FIND_PACKAGE
)
FetchContent_Declare(expected-lite
    GIT_REPOSITORY https://github.com/martinmoene/expected-lite.git
    GIT_TAG        v0.6.3
    GIT_SHALLOW    TRUE
    SYSTEM
    OVERRIDE_FIND_PACKAGE
)


set(BENCODE_BUILD_TESTS      OFF CACHE BOOL "" FORCE)
set(BENCODE_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(BENCODE_BUILD_DOCS       OFF CACHE BOOL "" FORCE)
set(BENCODE_ENABLE_INSTALL   OFF CACHE BOOL "" FORCE)
FetchContent_Declare(bencode
    GIT_REPOSITORY https://github.com/fbdtemme/bencode.git
    GIT_TAG        d30b335336c02f43100930b73e1da3fb8a388927   
    SYSTEM
)

FetchContent_MakeAvailable(fmt gsl-lite expected-lite bencode)

find_package(OpenSSL REQUIRED)   # SHA-1
find_package(CURL REQUIRED)      # HTTP GET for the tracker announce
