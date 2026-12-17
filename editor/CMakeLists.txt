cmake_minimum_required(VERSION 3.16)

project(omarchy-decoupage LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg Network Test)

add_library(decoupage_core STATIC
    src/core/SliceGraph.h
    src/core/SliceGraph.cpp
    src/core/ChunkModel.h
    src/core/ChunkModel.cpp
    src/core/LayoutPhysics.h
    src/core/LayoutPhysics.cpp
    src/core/MarkupModel.h
    src/core/MarkupModel.cpp
    src/core/UndoCommands.h
    src/core/UndoCommands.cpp
    src/core/Exporter.h
    src/core/Exporter.cpp
    src/core/SessionStore.h
    src/core/SessionStore.cpp
    src/theme/OmarchyTheme.h
    src/theme/OmarchyTheme.cpp
    src/theme/IconLoader.h
    src/theme/IconLoader.cpp
    src/settings/AppConfig.h
    src/settings/AppConfig.cpp
    src/settings/KeybindManager.h
    src/settings/KeybindManager.cpp
    src/ai/AiHelpers.h
    src/ai/ProviderRegistry.h
    src/ai/ProviderRegistry.cpp
    src/ai/AutoSlicerWorker.h
    src/ai/AutoSlicerWorker.cpp
    src/ai/ChunkFillWorker.h
    src/ai/ChunkFillWorker.cpp
    src/ui/SpringAnimator.h
    src/ui/SpringAnimator.cpp
    src/ui/CanvasView.h
    src/ui/CanvasView.cpp
    src/ui/AiPromptPopup.h
    src/ui/AiPromptPopup.cpp
    src/ui/SettingsDialog.h
    src/ui/SettingsDialog.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
    assets/icons.qrc
)

target_include_directories(decoupage_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(decoupage_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::Network
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(decoupage_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(omarchy-decoupage
    src/main.cpp
)

target_link_libraries(omarchy-decoupage PRIVATE
    decoupage_core
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(omarchy-decoupage PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()

macro(add_decoupage_test name src)
    add_executable(${name} ${src})
    target_link_libraries(${name} PRIVATE decoupage_core Qt6::Test)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endmacro()

add_decoupage_test(test_theme_and_icons tests/test_theme_and_icons.cpp)
add_decoupage_test(test_config_and_keybinds tests/test_config_and_keybinds.cpp)
add_decoupage_test(test_slice_graph tests/test_slice_graph.cpp)
add_decoupage_test(test_chunk_physics tests/test_chunk_physics.cpp)
add_decoupage_test(test_markup_undo_export tests/test_markup_undo_export.cpp)
add_decoupage_test(test_session_store tests/test_session_store.cpp)
add_decoupage_test(test_ai_providers tests/test_ai_providers.cpp)
add_decoupage_test(test_spring_and_canvas tests/test_spring_and_canvas.cpp)
add_decoupage_test(test_mainwindow_smoke tests/test_mainwindow_smoke.cpp)
add_decoupage_test(test_settings_dialog tests/test_settings_dialog.cpp)
