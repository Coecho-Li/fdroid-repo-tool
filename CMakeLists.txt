cmake_minimum_required(VERSION 3.16)
project(fdroid-repo-tool VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

include(FetchContent)
include(GNUInstallDirs)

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
  src/icons.cpp
  src/exec.cpp
)
target_include_directories(frt_core PUBLIC src)
target_link_libraries(frt_core PUBLIC tomlplusplus::tomlplusplus)
target_compile_definitions(frt_core PRIVATE
  FRT_PO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/po"
  FRT_INSTALL_PO_DIR="${CMAKE_INSTALL_FULL_DATADIR}/fdroid-repo-tool/po")

find_package(Threads REQUIRED)
add_library(frt_web STATIC
  src/web/http.cpp
  src/web/pages.cpp
  src/web/app.cpp
  src/web/api.cpp
)
target_link_libraries(frt_web PUBLIC frt_core Threads::Threads)
target_compile_definitions(frt_web PRIVATE FRT_VERSION="${PROJECT_VERSION}")

add_library(frt_client_core STATIC
  src/i18n.cpp
  src/json.cpp
  src/client/http.cpp
  src/client/api.cpp
  src/client/config.cpp
  src/client/messages.cpp
  src/client/notify.cpp
  src/client/render.cpp
)
target_include_directories(frt_client_core PUBLIC src
  $<TARGET_PROPERTY:tomlplusplus::tomlplusplus,INTERFACE_INCLUDE_DIRECTORIES>)
# The client uses toml++ in header-only mode so the binary stays independent
# of libtomlplusplus (keep only the C++ runtime in its shared dependencies).
target_compile_definitions(frt_client_core PUBLIC TOML_HEADER_ONLY=1)
target_compile_definitions(frt_client_core PRIVATE
  FRT_PO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/po"
  FRT_INSTALL_PO_DIR="${CMAKE_INSTALL_FULL_DATADIR}/fdroid-repo-tool/po")

add_executable(fdroid-repo-client
  src/client/main.cpp
)
target_link_libraries(fdroid-repo-client PRIVATE frt_client_core)
target_compile_definitions(fdroid-repo-client PRIVATE FRT_VERSION="${PROJECT_VERSION}")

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
  target_compile_options(frt_client_core PRIVATE -Wall -Wextra)
  target_compile_options(fdroid-repo-tool PRIVATE -Wall -Wextra)
  target_compile_options(fdroid-repo-client PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_executable(frt_tests tests/unit_tests.cpp)
target_link_libraries(frt_tests PRIVATE frt_web)
# The unit tests use assert(); do not let a Release build compile them out.
target_compile_options(frt_tests PRIVATE -UNDEBUG)
add_test(NAME unit COMMAND frt_tests)
add_executable(frt_client_tests tests/client_unit_tests.cpp)
target_link_libraries(frt_client_tests PRIVATE frt_client_core)
target_compile_options(frt_client_tests PRIVATE -UNDEBUG)
add_test(NAME client_unit COMMAND frt_client_tests)
add_test(NAME integration COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh $<TARGET_FILE:fdroid-repo-tool>)
add_test(NAME integration_unsigned COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration-unsigned.sh $<TARGET_FILE:fdroid-repo-tool>)
add_test(NAME integration_prep COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration-prep.sh $<TARGET_FILE:fdroid-repo-tool>)
add_test(NAME integration_api COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration-api.sh $<TARGET_FILE:fdroid-repo-tool> $<TARGET_FILE:fdroid-repo-client>)
add_test(NAME completion_smoke COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/completion_smoke.sh)
add_test(NAME socket_activation COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/socket_activation.sh $<TARGET_FILE:fdroid-repo-tool>)

# --- install / packaging ----------------------------------------------------
install(TARGETS fdroid-repo-tool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES README.md LICENSE docs/api-v1.md docs/api-v1.zh-CN.md
              docs/client.md docs/client.en.md docs/translating.md
        DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(DIRECTORY po/ DESTINATION ${CMAKE_INSTALL_DATADIR}/fdroid-repo-tool/po
        FILES_MATCHING PATTERN "*.po")
install(FILES examples/config.toml
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/examples)
install(FILES contrib/systemd/fdroid-repo-tool.service
              contrib/systemd/fdroid-repo-tool.socket
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/examples/systemd)

install(TARGETS fdroid-repo-client RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES README.md LICENSE docs/client.md docs/client.en.md
              docs/api-v1.md docs/api-v1.zh-CN.md docs/translating.md
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/fdroid-repo-client)
install(DIRECTORY po/ DESTINATION ${CMAKE_INSTALL_DATADIR}/fdroid-repo-tool/po
        FILES_MATCHING PATTERN "*.po")
install(FILES examples/client.toml
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/fdroid-repo-client/examples)
install(FILES completions/bash/fdroid-repo-client
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/bash-completion/completions)
install(FILES completions/zsh/_fdroid-repo-client
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/zsh/vendor-completions)
install(FILES completions/fish/fdroid-repo-client.fish
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/fish/vendor-completions.d)
install(FILES completions/bash/fdroid-repo-tool
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/bash-completion/completions)
install(FILES completions/zsh/_fdroid-repo-tool
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/zsh/vendor-completions)
install(FILES completions/fish/fdroid-repo-tool.fish
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/fish/vendor-completions.d)

set(CPACK_PACKAGE_NAME "fdroid-repo-tool")
set(CPACK_PACKAGE_VENDOR "Coecho-Li")
set(CPACK_PACKAGE_CONTACT "Coecho-Li <lixiaotumail@163.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "F-Droid repository release gate (TUI + web UI)")
set(CPACK_PACKAGE_DESCRIPTION "Scan and validate APK artifacts, preview the F-Droid index diff, publish through fdroidserver, verify the result, and maintain metadata through the TUI, CLI or a local web UI.")
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/Coecho-Li/fdroid-repo-tool")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "fdroid-repo-tool")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
set(CPACK_STRIP_FILES ON)

set(CPACK_GENERATOR "DEB")
set(CPACK_DEBIAN_PACKAGE_NAME "fdroid-repo-tool")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Coecho-Li <lixiaotumail@163.com>")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "${CPACK_PACKAGE_HOMEPAGE_URL}")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "fdroidserver, apksigner, python3, python3-yaml, python3-pil, androguard, default-jdk-headless")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
find_program(DPKG_SHLIBDEPS_EXECUTABLE dpkg-shlibdeps)
find_program(FILE_EXECUTABLE file)
if(DPKG_SHLIBDEPS_EXECUTABLE AND FILE_EXECUTABLE)
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
endif()

include(CPack)
