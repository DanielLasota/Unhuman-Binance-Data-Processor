include(FetchContent)

function(configureDependencies)
set(BUILD_TESTING OFF)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH OFF CACHE BOOL "" FORCE)
set(CURL_USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
set(CURL_HIDDEN_SYMBOLS OFF CACHE BOOL "" FORCE)
foreach(protocol DICT FILE FTP GOPHER IMAP LDAP LDAPS MQTT POP3 RTSP SMB SMTP TELNET TFTP WEBSOCKETS)
    set(CURL_DISABLE_${protocol} ON CACHE BOOL "" FORCE)
endforeach()
set(CURL_USE_OPENSSL ON CACHE BOOL "" FORCE)
find_package(OpenSSL 3.0 REQUIRED)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZLIB_BUILD_MINIZIP OFF CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
set(SIMDJSON_DEVELOPER_MODE OFF CACHE BOOL "" FORCE)

FetchContent_Declare(zlib URL https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.3.2 URL_HASH SHA256=b99a0b86c0ba9360ec7e78c4f1e43b1cbdf1e6936c8fa0f6835c0cd694a495a1 DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(curl URL https://codeload.github.com/curl/curl/tar.gz/refs/tags/curl-8_23_0 URL_HASH SHA256=d0605d5883124ef5ae64c6d2b307e1417c482b362583b57491fdf37d9a99a792 DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(simdjson URL https://codeload.github.com/simdjson/simdjson/tar.gz/refs/tags/v5.0.5 URL_HASH SHA256=50bb17769e1054ff1bfcd5dbbfcf33544c77f6ebdb31a318436ea0e47f78f571 DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(lwip URL https://codeload.github.com/lwip-tcpip/lwip/tar.gz/refs/tags/STABLE-2_2_1_RELEASE URL_HASH SHA256=ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539 DOWNLOAD_EXTRACT_TIMESTAMP TRUE SOURCE_SUBDIR no_subdirectory)
FetchContent_MakeAvailable(zlib curl simdjson lwip)

set(lwipCore "${lwip_SOURCE_DIR}/src/core")
add_library(lwip STATIC
    ${lwipCore}/init.c ${lwipCore}/def.c ${lwipCore}/inet_chksum.c ${lwipCore}/ip.c
    ${lwipCore}/mem.c ${lwipCore}/memp.c ${lwipCore}/netif.c ${lwipCore}/pbuf.c
    ${lwipCore}/stats.c ${lwipCore}/tcp.c ${lwipCore}/tcp_in.c ${lwipCore}/tcp_out.c
    ${lwipCore}/timeouts.c ${lwipCore}/ipv4/etharp.c ${lwipCore}/ipv4/ip4.c
    ${lwipCore}/ipv4/ip4_addr.c ${lwip_SOURCE_DIR}/src/netif/ethernet.c
)
target_include_directories(lwip SYSTEM PUBLIC core/lwip "${lwip_SOURCE_DIR}/src/include")
target_compile_options(lwip PRIVATE -fno-strict-aliasing -qopt-streaming-stores=never "$<$<CONFIG:Release>:-xHost>")
endfunction()

configureDependencies()
find_package(PkgConfig REQUIRED)
pkg_check_modules(psx REQUIRED IMPORTED_TARGET libpsx>=2.72)
pkg_check_modules(dpdk REQUIRED IMPORTED_TARGET libdpdk>=26.11)
set_property(TARGET PkgConfig::dpdk PROPERTY INTERFACE_COMPILE_OPTIONS "-include;rte_config.h;$<$<CONFIG:Debug>:-mssse3>")
