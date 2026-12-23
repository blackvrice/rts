# 3.28: SDK 가 요구하는 하한이자 FetchContent 의 EXCLUDE_FROM_ALL 지원 버전
cmake_minimum_required(VERSION 3.28)
project(RTS)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)

# 동시 컴파일 개수. 이 머신에서는 병렬도를 올리면 코드와 무관한 컴파일러 오류가
# 간헐적으로 납니다 (docs/11-BUILD-AND-RELEASE.md 9장). 그렇다고 직렬 빌드가 답은
# 아닙니다 — Ninja 는 증분 빌드이고 **실패한 컴파일 단위는 항상 다시 컴파일되므로**,
# 높은 병렬도로 몇 번 재시도하는 것이 -j 1 로 한 번 돌리는 것보다 전체 시간이 짧습니다.
# 실패한 명령의 산출물은 Ninja 가 완료로 기록하지 않기 때문에, 깨진 .obj 가 링크에
# 섞여 들어갈 수는 없습니다.
#
# 재시도는 scripts/build.ps1 이 대신 해 줍니다.
# 값을 바꾸려면 재구성 없이 캐시만 고치면 됩니다:
#   cmake -B cmake-build-debug -D RTS_COMPILE_JOBS=4
set(RTS_COMPILE_JOBS "12" CACHE STRING
        "Ninja 동시 컴파일 개수 (0 = 제한 없음)")

if(CMAKE_GENERATOR MATCHES "Ninja" AND NOT RTS_COMPILE_JOBS STREQUAL "0")
        set_property(GLOBAL PROPERTY JOB_POOLS rts_compile_pool=${RTS_COMPILE_JOBS})
        set(CMAKE_JOB_POOL_COMPILE rts_compile_pool)
        message(STATUS "RTS: 동시 컴파일 ${RTS_COMPILE_JOBS}개로 제한 (RTS_COMPILE_JOBS)")
endif()

# MinGW/GCC 는 기본적으로 cc1plus 의 어셈블리 출력을 %TEMP%\cc*.s 에 쓴 뒤
# as 가 그 파일을 읽습니다. 이 프로젝트에서 그 임시 파일이 쓰는 도중 사라지거나
# (error writing ...: No such file or directory) 읽는 도중 깨지는 실패가 반복됐습니다.
#
#   GameLogicManager_Match.cpp:358:1: fatal error: error writing to
#       C:\Users\...\Temp\cc7Nq0ge.s: No such file or directory
#
# 코드와 무관한 실패이고 같은 파일이 다시 돌리면 통과하므로, 원인은 컴파일러가
# 아니라 %TEMP% 를 건드리는 무언가(정리 도구·보안 소프트웨어·동시성)입니다.
# -pipe 는 그 중간 파일을 아예 만들지 않고 cc1plus 와 as 를 파이프로 잇습니다.
# 원인이 무엇이든 이 실패 경로 자체가 사라지고, 디스크 I/O 도 줄어듭니다.
# docs/11-BUILD-AND-RELEASE.md 9.1
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(-pipe)
endif()

# SFML Root Directory 설정
# 로컬 라이브러리 루트 (SFML-3.0.2/, imgui/). 기기마다 드라이브가 달라 캐시 변수로 둔다:
#   -D RTS_LIBS_DIR=E:/Libs
set(_rts_libs_default "D:/Libs")
if(NOT EXISTS "${_rts_libs_default}" AND EXISTS "E:/Libs")
        set(_rts_libs_default "E:/Libs")
endif()
set(RTS_LIBS_DIR "${_rts_libs_default}" CACHE PATH "SFML-3.0.2/ 와 imgui/ 가 있는 폴더")
set(SFML_DIR "${RTS_LIBS_DIR}/SFML-3.0.2/lib/cmake/SFML")
set(RTS_TINY_SWORDS_ROOT "${CMAKE_SOURCE_DIR}/Tiny Swords (Free Pack)/Tiny Swords (Free Pack)")
# Data files (JSON) consumed at runtime by DataRegistry. Resolved via a
# configured absolute path so the executable finds them regardless of CWD.
set(RTS_DATA_ROOT "${CMAKE_SOURCE_DIR}/data")
# Runtime audio assets (sfx/music) loaded by SonorytaAudioManager.
set(RTS_AUDIO_ROOT "${CMAKE_SOURCE_DIR}/assets/audio")

find_package(SFML 3 REQUIRED COMPONENTS System Window Graphics)
find_package(OpenGL REQUIRED)

configure_file(
        "${CMAKE_SOURCE_DIR}/include/platform/sfml/SfmlAssetPaths.hpp.in"
        "${CMAKE_BINARY_DIR}/generated/platform/sfml/SfmlAssetPaths.hpp"
        @ONLY
)

configure_file(
        "${CMAKE_SOURCE_DIR}/include/core/data/DataPaths.hpp.in"
        "${CMAKE_BINARY_DIR}/generated/core/data/DataPaths.hpp"
        @ONLY
)

include(CheckCXXSourceCompiles)

set(RTS_CRT_HEADER_TEST "#include <cstdlib>\n#include <ctime>\nint main(){return 0;}")
check_cxx_source_compiles("${RTS_CRT_HEADER_TEST}" RTS_CRT_HEADERS_COMPILE)

if(MINGW AND NOT RTS_CRT_HEADERS_COMPILE)
        set(RTS_PREVIOUS_CMAKE_REQUIRED_DEFINITIONS "${CMAKE_REQUIRED_DEFINITIONS}")
        set(CMAKE_REQUIRED_DEFINITIONS "-D_UCRT")

        check_cxx_source_compiles("${RTS_CRT_HEADER_TEST}" RTS_CRT_HEADERS_COMPILE_WITH_UCRT)

        set(CMAKE_REQUIRED_DEFINITIONS "${RTS_PREVIOUS_CMAKE_REQUIRED_DEFINITIONS}")

        if(RTS_CRT_HEADERS_COMPILE_WITH_UCRT)
                add_compile_definitions(_UCRT)
        else()
                message(FATAL_ERROR "The MinGW CRT headers do not compile with or without _UCRT.")
        endif()
endif()

# blackvrice SDK (Axiontela, Sonoryta). 위의 CRT 정의가 SDK 에도 적용되도록 그 뒤에 둔다.
include(cmake/RtsSdks.cmake)

# =========================
# ImGui 설정
# =========================
set(IMGUI_DIR "${RTS_LIBS_DIR}/imgui")

add_library(imgui STATIC
        ${IMGUI_DIR}/imgui.cpp
        ${IMGUI_DIR}/imgui_draw.cpp
        ${IMGUI_DIR}/imgui_widgets.cpp
        ${IMGUI_DIR}/imgui_tables.cpp
        ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
        ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
)

target_include_directories(imgui PUBLIC
        ${IMGUI_DIR}
        ${IMGUI_DIR}/backends
)

if(WIN32)
        target_link_libraries(imgui PUBLIC gdi32 dwmapi)
endif()

# =========================
# RTS 실행 파일
# =========================
add_executable(RTS
        src/main.cpp
        include/core/thread/ThreadBase.hpp
        include/core/di/DIContainer.hpp
        include/core/command/Command.hpp
        include/core/command/LogicCommandBus.hpp
        include/core/thread/LogicThread.hpp
        src/core/thread/LogicThread.cpp
        include/core/command/AudioCommand.hpp
        include/core/command/AudioCommandBus.hpp
        include/core/thread/AudioThread.hpp
        src/core/thread/AudioThread.cpp
        include/core/app/GameApp.hpp
        src/core/di/GameApp.cpp
        include/core/ecs/EntityId.hpp
        include/core/ecs/EntityManager.hpp
        include/core/sim/SimClock.hpp
        include/core/sim/SimVersion.hpp
        include/core/sim/Fixed.hpp
        src/core/sim/Fixed.cpp
        include/core/type/TypeId.hpp
        src/core/type/TypeId.cpp
        include/core/ui/IUIElement.hpp
        include/core/manager/ILogicManager.hpp
        include/platform/IWindow.hpp
        include/platform/sfml/sfmlWindow.hpp
        src/platform/sfml/SfmlWindow.cpp
        include/core/model/Vector2D.hpp
        include/core/Manager/IUIManager.hpp
        include/core/type/SceneType.hpp
        include/core/factory/UnitFactory.hpp
        include/core/data/CombatTypes.hpp
        include/core/data/UnitStaticData.hpp
        include/core/data/BuildingStaticData.hpp
        include/core/data/ResourceStaticData.hpp
        include/core/data/SpriteData.hpp
        include/core/data/DataRegistry.hpp
        include/core/data/DataPaths.hpp.in
        src/core/data/DataRegistry.cpp
        include/core/factory/BuildingFactory.hpp
        include/core/data/TileStaticData.hpp
        include/core/command/UICommandBus.hpp
        include/core/command/UICommand.hpp
        include/core/command/LogicCommand.hpp
        include/core/command/CommandRouterBase.hpp
        include/core/manager/CameraManager.hpp
        src/core/manager/CameraManager.cpp
        include/core/Manager/SceneManager.hpp
        src/core/manager/SceneManager.cpp
        include/core/scene/IScene.hpp
        include/game/game/GameScene.hpp
        src/game/game/GameScene.cpp
        include/game/game/GameLogicManager.hpp
        src/game/game/GameLogicManagerInternal.hpp
        include/game/game/systems/CollisionSystem.hpp
        src/game/game/systems/CollisionSystem.cpp
        include/game/game/systems/ControlGroupSystem.hpp
        src/game/game/systems/ControlGroupSystem.cpp
        include/game/game/systems/MovementSystem.hpp
        src/game/game/systems/MovementSystem.cpp
        include/game/game/systems/SelectionSystem.hpp
        src/game/game/systems/SelectionSystem.cpp
        include/game/game/GameUIManager.hpp
        include/game/login/LoginScene.hpp
        src/game/login/LoginScene.cpp
        include/game/login/LoginLogicManager.hpp
        include/game/login/LoginUIManager.hpp
        include/game/lobby/LobbyLogicManager.hpp
        include/game/lobby/LobbyUIManager.hpp
        include/game/lobby/LobbyScene.hpp
        src/game/lobby/LobbyScene.cpp
        src/game/login/LoginUIManager.cpp
        include/core/ui/TextBox.hpp
        include/core/ui/Signal.hpp
        src/core/ui/TextBox.cpp
        include/core/command/UIRenderCommand.hpp
        include/core/ui/UIRenderType.hpp
        include/core/builder/GameViewModelBuilder.hpp
        include/core/viewmodel/ViewModel.hpp
        include/core/render/RenderQueue.hpp
        include/core/render/RenderCommand.hpp
        include/core/render/IRenderManager.hpp
        include/core/render/RenderManager.hpp
        include/platform/sfml/SfmlRenderManager.hpp
        src/platform/sfml/SfmlRenderManager.cpp
        include/platform/sfml/SfmlHudOverlay.hpp
        src/platform/sfml/SfmlHudOverlay.cpp
        include/platform/sonoryta/SonorytaAudioManager.hpp
        src/platform/sonoryta/SonorytaAudioManager.cpp
        include/platform/sfml/SfmlAssetPaths.hpp.in
        include/core/render/RenderContext.hpp
        src/game/login/LoginLogicManager.cpp
        src/game/lobby/LobbyLogicManager.cpp
        src/game/lobby/LobbyUIManager.cpp
        src/game/game/GameUIManager.cpp
        src/game/game/GameLogicManager.cpp
        src/game/game/GameLogicManager_Orders.cpp
        src/game/game/GameLogicManager_Combat.cpp
        src/game/game/GameLogicManager_Economy.cpp
        src/game/game/GameLogicManager_Production.cpp
        src/game/game/GameLogicManager_Construction.cpp
        src/game/game/GameLogicManager_Match.cpp
        src/game/game/GameLogicManager_Replay.cpp
        src/game/game/GameLogicManager_Ai.cpp
        include/core/factory/SceneFacotry.hpp
        include/core/model/Key.hpp
        include/core/model/Event.hpp
        include/core/font/FontMetrics.hpp
        include/platform/sfml/SfmlFontMetrics.hpp
        include/core/font/FontTypes.hpp
        include/core/font/FontManager.hpp
        src/core/font/FontManager.cpp
        include/core/model/IElement.hpp
        include/core/model/IGameElement.hpp
        include/core/model/IUIElement.hpp
        include/core/model/Unit.hpp
        include/core/model/components/BuildComponent.hpp
        include/core/model/components/GatherComponent.hpp
        include/core/model/PlayerResourceState.hpp
        include/core/model/State.hpp
        include/core/model/Data.hpp
        include/core/model/Entity.hpp
        include/core/ui/SelectBox.hpp
        src/core/ui/SelectBox.cpp
        include/core/model/Rect.hpp
        include/core/model/IViewModel.hpp
        include/core/viewmodel/ViewSyncContext.hpp
        include/core/viewmodel/TickInterpolator.hpp
        include/core/model/UnitPanelViewModel.hpp
        include/core/viewmodel/UnitViewModel.hpp
        src/core/model/Unit.cpp
        src/core/viewmodel/UnitViewModel.cpp
        include/core/map/TileMapSoA.hpp
        include/core/world/GameWorld.hpp
        include/core/world/WorldRuntimeServices.hpp
        src/core/world/WorldRuntimeServices.cpp
        include/core/manager/PathManager.hpp
        src/core/manager/PathManager.cpp
        include/core/path/GridTypes.hpp
        include/core/path/IGridQuery.hpp
        include/core/path/Path.hpp
        include/core/world/GameWorldGridQuery.hpp
        src/core/world/GameWorld.cpp
        src/core/world/GameWorldGridQuery.cpp
        include/core/world/GridTransform.hpp
        src/core/model/Building.cpp
        src/core/tech/TechTreeValidator.cpp
        include/core/tech/TechTreeValidator.hpp
        include/core/data/TechTree.hpp
        src/core/replay/ReplayLog.cpp
        include/core/replay/ReplayLog.hpp
        src/core/map/FogOfWar.cpp
        src/core/model/Projectile.cpp
        src/core/model/ResourceNode.cpp
        src/core/viewmodel/BuildingViewModel.cpp
        src/core/viewmodel/ProjectileViewModel.cpp
        src/core/viewmodel/ResourceNodeViewModel.cpp
        include/core/map/FogOfWar.hpp
        include/core/map/MapData.hpp
        src/core/map/MapLoader.cpp
        include/core/model/Building.hpp
        include/core/model/Projectile.hpp
        include/core/model/ResourceNode.hpp
        include/core/model/UnitType.hpp
        include/core/viewmodel/BuildingViewModel.hpp
        include/core/viewmodel/ProjectileViewModel.hpp
        include/core/viewmodel/ResourceNodeViewModel.hpp
        include/core/manager/IAudioManager.hpp
)

# tmxlite
add_subdirectory(external/tmxlite/tmxlite)

if(MINGW AND TARGET tmxlite)
        target_compile_definitions(tmxlite PRIVATE __NO_MINGW_LFS)
endif()

target_include_directories(RTS PRIVATE
        include
        "${CMAKE_BINARY_DIR}/generated"
        external/json
)

target_link_libraries(RTS PRIVATE
        SFML::System
        SFML::Window
        SFML::Graphics
        Axiontela::IO
        Axiontela::Task
        Axiontela::Utility
        Sonoryta::Audio
        OpenGL::GL
        tmxlite
        imgui
)

if(BUILD_TESTING)
        # 두 테스트 타깃이 공유하는 시뮬레이션 소스. 한 곳에서만 관리한다.
        set(RTS_SIM_SOURCES
                src/core/data/DataRegistry.cpp
                src/core/manager/CameraManager.cpp
                src/core/manager/PathManager.cpp
                src/core/map/FogOfWar.cpp
                src/core/map/MapLoader.cpp
                src/core/model/Building.cpp
                src/core/model/Projectile.cpp
                src/core/model/ResourceNode.cpp
                src/core/model/Unit.cpp
                src/core/replay/ReplayLog.cpp
                src/core/sim/Fixed.cpp
                src/core/tech/TechTreeValidator.cpp
                src/core/type/TypeId.cpp
                src/core/ui/SelectBox.cpp
                src/core/viewmodel/BuildingViewModel.cpp
                src/core/viewmodel/ProjectileViewModel.cpp
                src/core/viewmodel/ResourceNodeViewModel.cpp
                src/core/viewmodel/UnitViewModel.cpp
                src/core/world/GameWorld.cpp
                src/core/world/GameWorldGridQuery.cpp
                src/core/world/WorldRuntimeServices.cpp
                src/game/game/GameUIManager.cpp
                src/game/game/GameLogicManager.cpp
                src/game/game/GameLogicManager_Orders.cpp
                src/game/game/GameLogicManager_Combat.cpp
                src/game/game/GameLogicManager_Economy.cpp
                src/game/game/GameLogicManager_Production.cpp
                src/game/game/GameLogicManager_Construction.cpp
                src/game/game/GameLogicManager_Match.cpp
                src/game/game/GameLogicManager_Replay.cpp
                src/game/game/GameLogicManager_Ai.cpp
                src/game/game/systems/CollisionSystem.cpp
                src/game/game/systems/ControlGroupSystem.cpp
                src/game/game/systems/MovementSystem.cpp
                src/game/game/systems/SelectionSystem.cpp
        )

        # 계약 검사 (그래픽 없는 런타임 계약). docs/10-TESTING.md L2
        add_executable(rts_headless_smoke
                tests/rts_headless_smoke.cpp
                ${RTS_SIM_SOURCES}
        )

        # 결정론 회귀 하네스이자 미래의 워크샵 맵 검증 도구. docs/10-TESTING.md L3
        add_executable(rts_sim_check
                tests/rts_sim_check.cpp
                ${RTS_SIM_SOURCES}
        )

        set(RTS_TEST_TARGETS rts_headless_smoke rts_sim_check)

        foreach(RTS_TEST_TARGET IN LISTS RTS_TEST_TARGETS)
                target_include_directories(${RTS_TEST_TARGET} PRIVATE
                        include
                        "${CMAKE_BINARY_DIR}/generated"
                        external/json
                )
                target_link_libraries(${RTS_TEST_TARGET} PRIVATE
                        SFML::System
                        SFML::Window
                        Axiontela::IO
                        Axiontela::Task
                        Axiontela::Utility
                        tmxlite
                )
        endforeach()

        set(RTS_GOLDEN_PORTFOLIO "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/portfolio.json")

        # L2 — 런타임 계약
        add_test(NAME rts_headless_smoke COMMAND rts_headless_smoke)

        # L1 — 데이터 정합성. 시뮬레이션을 돌리지 않고 data/ 만 본다.
        # 레지스트리가 모르는 id 도 등록하게 된 뒤(Phase 1.6c-4/5) 오타가 조용히
        # 새 타입이 되므로, 그것을 잡는 것이 이 검사의 목적이다.
        add_test(NAME data_validate
                COMMAND rts_sim_check --validate-data "${CMAKE_SOURCE_DIR}/data")

        # L3 — 결정론 회귀. docs/03-DETERMINISM.md 의 D1~D4 에 각각 대응한다.
        #
        # 기준 맵을 **명시**한다. --map 을 생략하면 GameLogicManager::defaultMapPath()
        # 를 타는데, 그 값이 바뀌면 테스트 이름은 그대로인 채 기준 맵이 조용히
        # 달라지고 골든 해시가 깨진다. 그때 원인을 "리팩터링이 동작을 바꿨다"로
        # 잘못 읽게 된다. 골든 값은 맵에 종속되므로 맵은 테스트가 정한다.
        set(RTS_GOLDEN_MAP "${CMAKE_SOURCE_DIR}/data/maps/portfolio.tmx")

        # D4: 골든 해시와 동일한가 (리팩터링이 동작을 바꾸지 않았다는 증명)
        add_test(NAME det_golden_portfolio
                COMMAND rts_sim_check --map "${RTS_GOLDEN_MAP}"
                        --ticks 90 --hash-at 0,30,90
                        --golden "${RTS_GOLDEN_PORTFOLIO}")
        # D1: 같은 입력을 2회 실행하면 같은 결과인가
        add_test(NAME det_repeat_run
                COMMAND rts_sim_check --map "${RTS_GOLDEN_MAP}" --ticks 90 --repeat)
        # D2: 45틱에서 Save -> 새 월드에 Load -> 이어서 실행해도 같은가
        add_test(NAME det_save_load
                COMMAND rts_sim_check --map "${RTS_GOLDEN_MAP}" --ticks 90 --save-at 45)
        # D3: 기록한 명령 스트림을 재생하면 같은 경기가 나오는가
        add_test(NAME det_replay_divergence
                COMMAND rts_sim_check --map "${RTS_GOLDEN_MAP}" --ticks 90 --replay-roundtrip)

        # 골든 값이 아직 채워지지 않았으면 det_golden_portfolio 는 사용법을 안내하며
        # 종료 코드 2로 실패한다. tests/golden/README.md 참조.
        set_tests_properties(det_golden_portfolio PROPERTIES
                FAIL_REGULAR_EXPRESSION "FAIL:")
endif()

if(MINGW)
        get_filename_component(RTS_COMPILER_RUNTIME_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)

        if(RTS_CRT_HEADERS_COMPILE_WITH_UCRT AND EXISTS "C:/msys64/ucrt64/bin")
                set(RTS_MINGW_RUNTIME_DIR "C:/msys64/ucrt64/bin")
        else()
                set(RTS_MINGW_RUNTIME_DIR "${RTS_COMPILER_RUNTIME_DIR}")
        endif()
endif()

add_custom_command(TARGET RTS POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${RTS_LIBS_DIR}/SFML-3.0.2/bin"
        $<TARGET_FILE_DIR:RTS>
)
foreach(RTS_TEST_TARGET IN LISTS RTS_TEST_TARGETS)
        if(TARGET ${RTS_TEST_TARGET})
                add_custom_command(TARGET ${RTS_TEST_TARGET} POST_BUILD
                        COMMAND ${CMAKE_COMMAND} -E copy_directory
                        "${RTS_LIBS_DIR}/SFML-3.0.2/bin"
                        $<TARGET_FILE_DIR:${RTS_TEST_TARGET}>
                )
        endif()
endforeach()

get_target_property(RTS_TMXLITE_TYPE tmxlite TYPE)
if(WIN32 AND RTS_TMXLITE_TYPE STREQUAL "SHARED_LIBRARY")
        add_custom_command(TARGET RTS POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:tmxlite>
                $<TARGET_FILE_DIR:RTS>
        )
        foreach(RTS_TEST_TARGET IN LISTS RTS_TEST_TARGETS)
                if(TARGET ${RTS_TEST_TARGET})
                        add_custom_command(TARGET ${RTS_TEST_TARGET} POST_BUILD
                                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                                $<TARGET_FILE:tmxlite>
                                $<TARGET_FILE_DIR:${RTS_TEST_TARGET}>
                        )
                endif()
        endforeach()
endif()

if(MINGW)
        foreach(RTS_RUNTIME_DLL libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
                if(EXISTS "${RTS_MINGW_RUNTIME_DIR}/${RTS_RUNTIME_DLL}")
                        add_custom_command(TARGET RTS POST_BUILD
                                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                                "${RTS_MINGW_RUNTIME_DIR}/${RTS_RUNTIME_DLL}"
                                $<TARGET_FILE_DIR:RTS>
                        )
                        foreach(RTS_TEST_TARGET IN LISTS RTS_TEST_TARGETS)
                                if(TARGET ${RTS_TEST_TARGET})
                                        add_custom_command(TARGET ${RTS_TEST_TARGET} POST_BUILD
                                                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                                                "${RTS_MINGW_RUNTIME_DIR}/${RTS_RUNTIME_DLL}"
                                                $<TARGET_FILE_DIR:${RTS_TEST_TARGET}>
                                        )
                                endif()
                        endforeach()
                endif()
        endforeach()
endif()
