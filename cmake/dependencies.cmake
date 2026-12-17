# Third-party dependencies.
# fbdtemme/bencode and the three libraries it requires (fmt, gsl-lite, expected-lite).
# Installed from Ubuntu packages:
# OpenSSL (libssl-dev) and libcurl (libcurl4-openssl-dev).

include(FetchContent)

# No SYSTEM option below: CMake 3.25.1 (the class container) adds it to the
# URL list and fails with "At least one entry of URL is a path". The
# set_target_properties call after FetchContent_MakeAvailable does its job.

# fbdtemme/bencode calls find_package(fmt / gsl-lite / expected-lite CONFIG REQUIRED).
# OVERRIDE_FIND_PACKAGE makes those calls pick up the copies downloaded here.
FetchContent_Declare(fmt
    URL https://github.com/fmtlib/fmt/archive/refs/tags/9.1.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    OVERRIDE_FIND_PACKAGE
)
FetchContent_Declare(gsl-lite
    URL https://github.com/gsl-lite/gsl-lite/archive/refs/tags/v0.41.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    OVERRIDE_FIND_PACKAGE
)
FetchContent_Declare(expected-lite
    URL https://github.com/martinmoene/expected-lite/archive/refs/tags/v0.6.3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    OVERRIDE_FIND_PACKAGE
)


set(BENCODE_BUILD_TESTS      OFF CACHE BOOL "" FORCE)
set(BENCODE_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(BENCODE_BUILD_DOCS       OFF CACHE BOOL "" FORCE)
set(BENCODE_ENABLE_INSTALL   OFF CACHE BOOL "" FORCE)
FetchContent_Declare(bencode
    URL https://github.com/fbdtemme/bencode/archive/d30b335336c02f43100930b73e1da3fb8a388927.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

FetchContent_MakeAvailable(fmt gsl-lite expected-lite bencode)

# Treat the libraries' headers as system headers, so their warnings don't
# flood our build (the target property works on CMake 3.25.1, unlike the
# SYSTEM option of FetchContent_Declare).
set_target_properties(bencode fmt PROPERTIES SYSTEM TRUE)

find_package(OpenSSL REQUIRED)   # SHA-1
find_package(CURL REQUIRED)      # HTTP GET for the tracker announce
