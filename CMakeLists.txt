cmake_minimum_required(VERSION 3.16)
project(fdroid-repo-tool VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

include(FetchContent)

# --- FTXUI: prefer the system package (Debian trixie ships libftxui-dev) ----
find_package(ftxui CONFIG QUIET)
if(NOT ftxui_FOUND)
  message(STATUS "ftxui not found locally, fetching v6.1.9")
  FetchContent_Declare(ftxui
    GIT_REPOSITORY https://github.com/ArthurSonzogni/FTXUI
    GIT_TAG v6.1.9
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(ftxui)
endif()

# --- toml++ -----------------------------------------------------------------
find_package(tomlplusplus CONFIG QUIET)
if(NOT tomlplusplus_FOUND)
  message(STATUS "tomlplusplus not found locally, fetching v3.4.0")
  FetchContent_Declare(tomlplusplus
    GIT_REPOSITORY https://github.com/marzer/tomlplusplus
    GIT_TAG v3.4.0
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(tomlplusplus)
endif()

add_library(frt_core STATIC
  src/i18n.cpp
  src/config.cpp
  src/json.cpp
  src/yaml.cpp
  src/apk.cpp
  src/scan.cpp
  src/stage.cpp
  src/repo_state.cpp
  src/checks.cpp
  src/diff.cpp
  src/publish.cpp
  src/release.cpp
  src/exec.cpp
)
target_include_directories(frt_core PUBLIC src)
target_link_libraries(frt_core PUBLIC tomlplusplus::tomlplusplus)

find_package(Threads REQUIRED)
add_library(frt_web STATIC
  src/web/http.cpp
  src/web/pages.cpp
  src/web/app.cpp
)
target_link_libraries(frt_web PUBLIC frt_core Threads::Threads)

add_executable(fdroid-repo-tool
  src/main.cpp
  src/ui/app.cpp
)
target_link_libraries(fdroid-repo-tool PRIVATE
  frt_web
  ftxui::component
  ftxui::dom
  ftxui::screen
)
target_compile_definitions(fdroid-repo-tool PRIVATE FRT_VERSION="${PROJECT_VERSION}")

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(frt_core PRIVATE -Wall -Wextra)
  target_compile_options(frt_web PRIVATE -Wall -Wextra)
  target_compile_options(fdroid-repo-tool PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_executable(frt_tests tests/unit_tests.cpp)
target_link_libraries(frt_tests PRIVATE frt_web)
# The unit tests use assert(); do not let a Release build compile them out.
target_compile_options(frt_tests PRIVATE -UNDEBUG)
add_test(NAME unit COMMAND frt_tests)
add_test(NAME integration COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh $<TARGET_FILE:fdroid-repo-tool>)
add_test(NAME integration_unsigned COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration-unsigned.sh $<TARGET_FILE:fdroid-repo-tool>)

# --- install / packaging ----------------------------------------------------
include(GNUInstallDirs)
install(TARGETS fdroid-repo-tool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES README.md LICENSE
        DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES examples/config.toml
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/examples)

set(CPACK_PACKAGE_NAME "fdroid-repo-tool")
set(CPACK_PACKAGE_VENDOR "Jianyin Li")
set(CPACK_PACKAGE_CONTACT "Jianyin Li <lixiaotumail@163.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "F-Droid repository release gate (TUI + web UI)")
set(CPACK_PACKAGE_DESCRIPTION "Scan and validate APK artifacts, preview the F-Droid index diff, publish through fdroidserver, verify the result, and maintain metadata through the TUI, CLI or a local web UI.")
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/Jianyin-Li/fdroid-repo-tool")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "fdroid-repo-tool")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
set(CPACK_STRIP_FILES ON)

set(CPACK_GENERATOR "DEB")
set(CPACK_DEBIAN_PACKAGE_NAME "fdroid-repo-tool")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Jianyin Li <lixiaotumail@163.com>")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "${CPACK_PACKAGE_HOMEPAGE_URL}")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "fdroidserver, apksigner, python3, unzip, default-jdk-headless")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
find_program(DPKG_SHLIBDEPS_EXECUTABLE dpkg-shlibdeps)
find_program(FILE_EXECUTABLE file)
if(DPKG_SHLIBDEPS_EXECUTABLE AND FILE_EXECUTABLE)
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
endif()

include(CPack)
