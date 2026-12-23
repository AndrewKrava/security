cmake_minimum_required(VERSION 3.16)

project(KeySignDemo VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# Point CMake at the Qt 6.8 kit if the caller did not set CMAKE_PREFIX_PATH.
if(NOT DEFINED CMAKE_PREFIX_PATH AND EXISTS "/home/andrew/Qt68/6.8.3/gcc_64")
    set(CMAKE_PREFIX_PATH "/home/andrew/Qt68/6.8.3/gcc_64")
endif()

find_package(Qt6 REQUIRED COMPONENTS Quick)
find_package(OpenSSL REQUIRED)

# One signing backend is compiled, chosen by the target OS. Each uses that
# system's native hardware key store, so there is no shared third-party TPM
# library to build or ship.
#   - Android : the Android Keystore via JNI (needs only Qt + a Java helper).
#   - Windows : CNG Platform Crypto Provider (ncrypt, part of the Windows SDK).
#   - Linux   : the TPM via tss2 ESYS (libtss2-dev; pkg-config finds it).
set(BACKEND_SRC "")
set(BACKEND_LIBS "")
set(BACKEND_INCLUDES "")

if(ANDROID)
    message(STATUS "KeySignDemo: backend = Android Keystore (JNI)")
    set(BACKEND_SRC AndroidKeystoreBackend.h AndroidKeystoreBackend.cpp)
    # The Java helper (android/src/...) is bundled via the package source dir.
    set(QT_ANDROID_PACKAGE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/android)
elseif(WIN32)
    message(STATUS "KeySignDemo: backend = Windows CNG (Platform Crypto Provider)")
    set(BACKEND_SRC WinTpmKeyBackend.h WinTpmKeyBackend.cpp)
    set(BACKEND_LIBS ncrypt crypt32)
else()
    message(STATUS "KeySignDemo: backend = Linux TPM (tss2 ESYS)")
    set(BACKEND_SRC TpmKeyBackend.h TpmKeyBackend.cpp)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(TSS2_ESYS   REQUIRED IMPORTED_TARGET tss2-esys)
    pkg_check_modules(TSS2_TCTILDR REQUIRED IMPORTED_TARGET tss2-tctildr)
    pkg_check_modules(TSS2_MU     REQUIRED IMPORTED_TARGET tss2-mu)
    pkg_check_modules(TSS2_RC IMPORTED_TARGET tss2-rc)
    list(APPEND BACKEND_LIBS PkgConfig::TSS2_ESYS PkgConfig::TSS2_TCTILDR PkgConfig::TSS2_MU)
    if(TSS2_RC_FOUND)
        list(APPEND BACKEND_LIBS PkgConfig::TSS2_RC)
    endif()
endif()

qt_standard_project_setup(REQUIRES 6.5)

qt_add_executable(appKeySignDemo
    main.cpp
    CryptoBackend.h
    CryptoBackend.cpp
    IKeyBackend.h
    ${BACKEND_SRC}
)

if(TSS2_RC_FOUND)
    target_compile_definitions(appKeySignDemo PRIVATE HAVE_TSS2_RC)
endif()

qt_add_qml_module(appKeySignDemo
    URI SecurityDemo
    VERSION 1.0
    QML_FILES
        Main.qml
)

target_link_libraries(appKeySignDemo PRIVATE
    Qt6::Quick
    OpenSSL::Crypto
    ${BACKEND_LIBS}
)
target_include_directories(appKeySignDemo PRIVATE ${BACKEND_INCLUDES})
