cmake_minimum_required(VERSION 3.16)

project(PulseIMWidgets VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql WebSockets)

qt_standard_project_setup()

add_library(argon2 STATIC
    third_party/argon2/src/argon2.c
    third_party/argon2/src/core.c
    third_party/argon2/src/encoding.c
    third_party/argon2/src/ref.c
    third_party/argon2/src/thread.c
    third_party/argon2/src/blake2/blake2b.c
)
target_include_directories(argon2 PUBLIC
    third_party/argon2/include
    third_party/argon2/src
    third_party/argon2/src/blake2
)
target_compile_definitions(argon2 PRIVATE _CRT_SECURE_NO_WARNINGS)

qt_add_executable(PulseIMWidgets
    main.cpp
    network/websocketclient.cpp
    network/websocketclient.h
    services/chatservice.cpp
    services/chatservice.h
    services/databasemanager.cpp
    services/databasemanager.h
    services/cryptoservice.cpp
    services/cryptoservice.h
    services/fileservice.cpp
    services/fileservice.h
    services/messagerepository.cpp
    services/messagerepository.h
    services/userrepository.cpp
    services/userrepository.h
    services/grouprepository.cpp
    services/grouprepository.h
    mainwindow.cpp
    mainwindow.h
    mainwindow.ui
    resources/resources.qrc
    resources/app.rc
)

target_link_libraries(PulseIMWidgets PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Sql
    Qt${QT_VERSION_MAJOR}::WebSockets
    argon2
    bcrypt
)

set_target_properties(PulseIMWidgets PROPERTIES
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

include(GNUInstallDirs)
install(TARGETS PulseIMWidgets
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
