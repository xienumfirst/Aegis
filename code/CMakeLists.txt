cmake_minimum_required(VERSION 3.16)

project(Aegis VERSION 0.1 LANGUAGES C CXX)

if(WIN32)
    enable_language(RC)
endif()

option(AEGIS_ELEVATE_ON_START "Request administrator privileges when launching the Windows GUI" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Test)

add_subdirectory(third_party/libsodium_stable)

# Aegis only uses libcurl for SMTP/SMTPS delivery.  Build a static Windows
# library with Schannel so the application does not require OpenSSL or an
# additional CA bundle at runtime.
set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(CURL_ENABLE_EXPORT_TARGET OFF CACHE BOOL "" FORCE)
set(CURL_ENABLE_SSL ON CACHE BOOL "" FORCE)
set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
set(CURL_DEFAULT_SSL_BACKEND "schannel" CACHE STRING "" FORCE)
set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH OFF CACHE BOOL "" FORCE)
set(CURL_USE_GSASL OFF CACHE BOOL "" FORCE)
set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
set(USE_NGTCP2 OFF CACHE BOOL "" FORCE)
set(USE_QUICHE OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_HTTP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_DICT ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_FILE ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_FTP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_GOPHER ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_IMAP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAPS ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_MQTT ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_POP3 ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_RTSP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_TELNET ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_TFTP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_WEBSOCKETS ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_PROXY ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_NETRC ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_MIME ON CACHE BOOL "" FORCE)
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_Perl ON)
add_subdirectory(third_party/libcurl)
unset(CMAKE_DISABLE_FIND_PACKAGE_Perl)
set_target_properties(libcurl_object libcurl_static PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

add_library(lz4 STATIC
    third_party/lz4/lz4.c
)
target_include_directories(lz4 PUBLIC third_party/lz4)
set_target_properties(lz4 PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

set(BACKUP_CORE_SOURCES
    src/core/BackupArchive.h
    src/core/BackupArchive.cpp
    src/core/CompressionArchive.h
    src/core/CompressionArchive.cpp
    src/core/CompressionStrategy.h
    src/core/CompressionStrategy.cpp
    src/core/EncryptionStrategy.h
    src/core/EncryptionStrategy.cpp
    src/core/BackupEngine.h
    src/core/BackupEngine.cpp
    src/core/BackupManifest.h
    src/core/BackupManifest.cpp
    src/core/BackupTypes.h
    src/core/AutomationTypes.h
    src/core/FileSystemUtils.h
    src/core/FileSystemUtils.cpp
    src/core/FileScanner.h
    src/core/FileScanner.cpp
    src/core/WindowsLinkHelper.h
    src/core/WindowsLinkHelper.cpp
    src/service/BackupManager.h
    src/service/BackupManager.cpp
    src/service/AutomationConfigStore.h
    src/service/AutomationConfigStore.cpp
    src/service/BackupRetentionManager.h
    src/service/BackupRetentionManager.cpp
    src/service/SmtpCredentialStore.h
    src/service/SmtpCredentialStore.cpp
    src/service/EmailNotificationService.h
    src/service/EmailNotificationService.cpp
    src/service/AutomaticBackupService.h
    src/service/AutomaticBackupService.cpp
    src/service/SingleInstanceGuard.h
    src/service/SingleInstanceGuard.cpp
    src/service/DirectoryChangeMonitor.h
    src/service/DirectoryChangeMonitor.cpp
)

add_library(backup_core STATIC ${BACKUP_CORE_SOURCES})
target_include_directories(backup_core PUBLIC src)
target_link_libraries(backup_core PUBLIC Qt6::Core)
target_link_libraries(backup_core PRIVATE lz4 libsodium CURL::libcurl)
if(WIN32)
    target_link_libraries(backup_core PUBLIC shell32 advapi32)
endif()

set(APP_SOURCES
    src/main.cpp
    src/gui/MainWindow.h
    src/gui/MainWindow.cpp
    src/gui/AutomationPage.h
    src/gui/AutomationPage.cpp
    src/gui/FileDialogHelper.h
    src/gui/FileDialogHelper.cpp
    src/gui/PipelineIndicator.h
    src/gui/PipelineIndicator.cpp
    src/gui/Theme.h
    resources/app.qrc
)

if(WIN32)
    set(AEGIS_EXECUTION_LEVEL "asInvoker")
    if(AEGIS_ELEVATE_ON_START)
        set(AEGIS_EXECUTION_LEVEL "requireAdministrator")
    endif()

    set(AEGIS_GENERATED_RESOURCE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(AEGIS_MANIFEST_FILE "${AEGIS_GENERATED_RESOURCE_DIR}/app.manifest")
    set(AEGIS_RC_FILE "${AEGIS_GENERATED_RESOURCE_DIR}/app.rc")
    file(TO_CMAKE_PATH "${AEGIS_MANIFEST_FILE}" AEGIS_MANIFEST_FILE_RC)

    configure_file(resources/app.manifest.in
                   "${AEGIS_MANIFEST_FILE}"
                   @ONLY)
    configure_file(resources/app.rc.in
                   "${AEGIS_RC_FILE}"
                   @ONLY)
    set_source_files_properties("${AEGIS_RC_FILE}"
        PROPERTIES OBJECT_DEPENDS "${AEGIS_MANIFEST_FILE}"
    )
    list(APPEND APP_SOURCES "${AEGIS_RC_FILE}")
endif()

qt_add_executable(code
    ${APP_SOURCES}
)

target_link_libraries(code PRIVATE Qt6::Widgets backup_core)

if(WIN32)
    set_target_properties(code PROPERTIES WIN32_EXECUTABLE TRUE)

    get_target_property(QT_QMAKE_EXECUTABLE Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(QT_BIN_DIR "${QT_QMAKE_EXECUTABLE}" DIRECTORY)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${QT_BIN_DIR}")

    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET code POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                    "$<TARGET_FILE:code>"
                    --no-translations
                    --no-system-d3d-compiler
                    --no-opengl-sw
            COMMENT "Deploying Qt runtime libraries for code.exe"
            VERBATIM
        )
    endif()
endif()

enable_testing()

set(BACKUP_TEST_TARGETS)

function(add_backup_test target_name source_file)
    qt_add_executable(${target_name}
        ${source_file}
    )

    target_link_libraries(${target_name} PRIVATE Qt6::Test backup_core)
    add_test(NAME ${target_name} COMMAND ${target_name})
    set(updated_test_targets ${BACKUP_TEST_TARGETS})
    list(APPEND updated_test_targets ${target_name})
    set(BACKUP_TEST_TARGETS ${updated_test_targets} PARENT_SCOPE)
endfunction()

add_backup_test(file_scanner_tests tests/FileScannerTest.cpp)
add_backup_test(backup_manifest_tests tests/BackupManifestTest.cpp)
add_backup_test(backup_engine_directory_tests tests/BackupEngineDirectoryTest.cpp)
add_backup_test(backup_package_tests tests/BackupPackageTest.cpp)
add_backup_test(backup_restore_behavior_tests tests/BackupRestoreBehaviorTest.cpp)
add_backup_test(compression_strategy_tests tests/CompressionStrategyTest.cpp)
add_backup_test(compression_archive_tests tests/CompressionArchiveTest.cpp)
add_backup_test(encryption_strategy_tests tests/EncryptionStrategyTest.cpp)
add_backup_test(libsodium_capability_tests tests/LibsodiumCapabilityTest.cpp)
target_link_libraries(libsodium_capability_tests PRIVATE libsodium)
add_backup_test(automation_config_store_tests tests/AutomationConfigStoreTest.cpp)
add_backup_test(backup_retention_manager_tests tests/BackupRetentionManagerTest.cpp)
add_backup_test(backup_manager_tests tests/BackupManagerTest.cpp)
add_backup_test(automatic_backup_service_tests tests/AutomaticBackupServiceTest.cpp)
add_backup_test(single_instance_guard_tests tests/SingleInstanceGuardTest.cpp)
add_backup_test(directory_change_monitor_tests tests/DirectoryChangeMonitorTest.cpp)
add_backup_test(email_notification_service_tests tests/EmailNotificationServiceTest.cpp)

# Manual SMTP diagnostic target. It is intentionally excluded from the normal
# build and CTest because running it sends a real email.
add_executable(smtp_manual_test EXCLUDE_FROM_ALL
    tests/SmtpManualTest.cpp
)
target_link_libraries(smtp_manual_test PRIVATE CURL::libcurl)
set_target_properties(smtp_manual_test PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

get_filename_component(CXX_RUNTIME_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
foreach(test_target IN LISTS BACKUP_TEST_TARGETS)
    set_tests_properties(${test_target} PROPERTIES
        ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;PATH=path_list_prepend:${CXX_RUNTIME_DIR}"
    )
endforeach()

function(apply_project_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /utf-8 /W4)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
        if(MINGW)
            target_compile_options(${target_name} PRIVATE -finput-charset=UTF-8 -fexec-charset=UTF-8)
        endif()
    endif()
endfunction()

apply_project_warnings(backup_core)
apply_project_warnings(code)
apply_project_warnings(smtp_manual_test)
foreach(test_target IN LISTS BACKUP_TEST_TARGETS)
    apply_project_warnings(${test_target})
endforeach()
