# 3.28: SDK 가 요구하는 하한이자 FetchContent 의 EXCLUDE_FROM_ALL 지원 버전
cmake_minimum_required(VERSION 3.28)
project(RTS)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)

# Headless-only builds skip the window/render/audio SDKs and the RTS executable so
# the simulation tests can be configured on any machine (Linux CI, cloud agents).
# The normal Windows/CLion build leaves this OFF.
option(RTS_HEADLESS_ONLY "Build only the headless simulation test targets" OFF)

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

set(RTS_TINY_SWORDS_ROOT "${CMAKE_SOURCE_DIR}/Tiny Swords (Free Pack)/Tiny Swords (Free Pack)")
# Data files (JSON) consumed at runtime by DataRegistry. Resolved via a
# configured absolute path so the executable finds them regardless of CWD.
set(RTS_DATA_ROOT "${CMAKE_SOURCE_DIR}/data")
# Runtime audio assets (sfx/music) loaded by SonorytaAudioManager.
set(RTS_AUDIO_ROOT "${CMAKE_SOURCE_DIR}/assets/audio")

configure_file(
        "${CMAKE_SOURCE_DIR}/include/platform/AssetPaths.hpp.in"
        "${CMAKE_BINARY_DIR}/generated/platform/AssetPaths.hpp"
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

# blackvrice SDK. 위의 CRT 정의가 SDK 에도 적용되도록 그 뒤에 둔다.
include(cmake/RtsSdks.cmake)

if(NOT RTS_HEADLESS_ONLY)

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
        include/core/app/MatchConfig.hpp
        include/core/app/UserSettings.hpp
        src/core/di/GameApp.cpp
        include/core/ecs/EntityId.hpp
        include/core/ecs/EntityManager.hpp
        include/core/sim/SimClock.hpp
        include/core/sim/GameSpeed.hpp
        include/core/sim/SimVersion.hpp
        include/core/sim/Fixed.hpp
        src/core/sim/Fixed.cpp
        include/core/type/TypeId.hpp
        src/core/type/TypeId.cpp
        include/core/ui/IUIElement.hpp
        include/core/manager/ILogicManager.hpp
        include/platform/IWindow.hpp
        include/platform/win32/Win32Window.hpp
        src/platform/win32/Win32Window.cpp
        src/platform/win32/game.rc
        include/platform/win32/Win32FontMetrics.hpp
        src/platform/win32/Win32FontMetrics.cpp
        include/core/model/Vector2D.hpp
        include/core/manager/IUIManager.hpp
        include/core/type/SceneType.hpp
        include/core/factory/UnitFactory.hpp
        include/core/data/CombatTypes.hpp
        include/core/data/UnitStaticData.hpp
        include/core/data/BuildingStaticData.hpp
        include/core/data/RaceStaticData.hpp
        include/core/data/ResourceStaticData.hpp
        include/core/data/SpriteData.hpp
        include/core/data/ResearchData.hpp
        include/core/data/TerrainData.hpp
        include/core/data/DataRegistry.hpp
        include/core/data/TypeIdJson.hpp
        include/core/data/DataPaths.hpp.in
        src/core/app/UserSettings.cpp
        src/core/data/DataRegistry.cpp
        src/core/data/DataRegistry_Research.cpp
        src/core/data/DataRegistry_Terrain.cpp
        include/core/factory/BuildingFactory.hpp
        include/core/data/TileStaticData.hpp
        include/core/command/UICommandBus.hpp
        include/core/command/UICommand.hpp
        include/core/command/LogicCommand.hpp
        include/core/command/CommandRouterBase.hpp
        include/core/manager/CameraManager.hpp
        src/core/manager/CameraManager.cpp
        include/core/manager/SceneManager.hpp
        src/core/manager/SceneManager.cpp
        include/core/scene/IScene.hpp
        include/game/game/GameScene.hpp
        src/game/game/GameScene.cpp
        include/game/game/GameLogicManager.hpp
        include/game/game/systems/AttackRoutePlanner.hpp
        src/game/game/systems/AttackRoutePlanner.cpp
        include/game/game/systems/WalkGeometry.hpp
        include/game/game/systems/GiveWay.hpp
        src/game/game/systems/GiveWay.cpp
        include/game/game/systems/StandingCrowd.hpp
        src/game/game/systems/StandingCrowd.cpp
        include/game/game/systems/WayOut.hpp
        src/game/game/systems/WayOut.cpp
        include/game/game/systems/WorkRoutePlanner.hpp
        src/game/game/systems/WorkRoutePlanner.cpp
        include/game/game/systems/CollisionSystem.hpp
        src/game/game/systems/CollisionSystem.cpp
        include/game/game/systems/ControlGroupSystem.hpp
        src/game/game/systems/ControlGroupSystem.cpp
        include/game/game/systems/MovementSystem.hpp
        src/game/game/systems/MovementSystem.cpp
        include/game/game/systems/SelectionSystem.hpp
        src/game/game/systems/SelectionSystem.cpp
        include/game/game/systems/GameplayQueries.hpp
        src/game/game/systems/GameplayQueries.cpp
        include/game/game/systems/EconomySystem.hpp
        src/game/game/systems/EconomySystem.cpp
        include/game/game/systems/ProductionSystem.hpp
        src/game/game/systems/ProductionSystem.cpp
        include/game/game/systems/BuildingMendSystem.hpp
        include/game/game/systems/ConstructionSystem.hpp
        src/game/game/systems/BuildingMendSystem.cpp
        src/game/game/systems/ConstructionSystem.cpp
        include/game/game/systems/AuraSystem.hpp
        include/game/game/systems/ConversionSystem.hpp
        include/game/game/systems/FusionSystem.hpp
        include/game/game/systems/AbilitySystem.hpp
        include/game/game/systems/ResearchSystem.hpp
        include/game/game/systems/SkillSystem.hpp
        include/game/game/systems/RemainsSystem.hpp
        include/game/game/systems/RiftSystem.hpp
        include/game/game/systems/RepairSystem.hpp
        src/game/game/systems/AuraSystem.cpp
        src/game/game/systems/ConversionSystem.cpp
        src/game/game/systems/FusionSystem.cpp
        src/game/game/systems/AbilitySystem.cpp
        src/game/game/systems/ResearchSystem.cpp
        src/game/game/systems/SkillSystem.cpp
        src/game/game/systems/RemainsSystem.cpp
        src/game/game/systems/RiftSystem.cpp
        src/game/game/systems/RepairSystem.cpp
        include/game/game/systems/CombatSystem.hpp
        src/game/game/systems/CombatSystem.cpp
        include/game/game/systems/UnitOrderSystem.hpp
        src/game/game/systems/UnitOrderSystem.cpp
        include/game/game/systems/AiController.hpp
        src/game/game/systems/AiController.cpp
        src/game/game/systems/AiController_Research.cpp
        include/game/game/systems/MatchRules.hpp
        src/game/game/systems/MatchRules.cpp
        include/game/game/systems/FeedbackSystem.hpp
        src/game/game/systems/FeedbackSystem.cpp
        include/game/game/systems/MatchSnapshot.hpp
        src/game/game/systems/MatchSnapshot.cpp
        include/game/game/GameUIManager.hpp
        include/game/game/WorldEffects.hpp
        include/game/game/PropPictures.hpp
        include/game/game/AttackAlerts.hpp
        include/game/game/GameMenu.hpp
        include/game/game/OrderNotice.hpp
        include/game/game/ResultScreen.hpp
        include/game/PlayerColors.hpp
        include/game/game/CommandTooltip.hpp
        include/game/lobby/LobbyLogicManager.hpp
        include/game/lobby/LobbyUIManager.hpp
        include/game/lobby/MapChooser.hpp
        include/game/lobby/LobbyScene.hpp
        src/game/lobby/LobbyScene.cpp
        include/core/ui/TextBox.hpp
        include/core/ui/Signal.hpp
        src/core/ui/TextBox.cpp
        include/core/command/UIRenderCommand.hpp
        include/core/ui/HudMetrics.hpp
        include/core/ui/UIRenderType.hpp
        include/core/builder/GameViewModelBuilder.hpp
        include/core/viewmodel/ViewModel.hpp
        include/core/render/RenderQueue.hpp
        include/core/render/RenderCommand.hpp
        include/core/render/IRenderManager.hpp
        include/core/render/RenderManager.hpp
        include/platform/interforyta/GpuContext.hpp
        src/platform/interforyta/GpuContext.cpp
        include/platform/interforyta/TextureStore.hpp
        src/platform/interforyta/TextureStore.cpp
        include/platform/interforyta/SceneRenderer.hpp
        src/platform/interforyta/SceneRenderer.cpp
        src/platform/interforyta/SceneRenderer_Terrain.cpp
        include/platform/interforyta/UiCanvas.hpp
        src/platform/interforyta/UiCanvas.cpp
        include/platform/interforyta/HudWidgets.hpp
        src/platform/interforyta/HudWidgets.cpp
        include/platform/interforyta/HudOverlay.hpp
        src/platform/interforyta/HudOverlay.cpp
        include/platform/interforyta/InterforytaRenderManager.hpp
        src/platform/interforyta/InterforytaRenderManager.cpp
        include/platform/sonoryta/SonorytaAudioManager.hpp
        src/platform/sonoryta/SonorytaAudioManager.cpp
        include/platform/AssetPaths.hpp.in
        include/core/render/RenderContext.hpp
        src/game/lobby/LobbyLogicManager.cpp
        src/game/lobby/LobbyUIManager.cpp
        src/game/lobby/MapChooser.cpp
        src/game/game/GameUIManager.cpp
        src/game/game/GameUIManager_Abilities.cpp
        src/game/game/GameUIManager_Orders.cpp
        src/game/game/GameUIManager_Research.cpp
        src/game/game/GameUIManager_Menu.cpp
        src/game/game/HiddenUnits.cpp
        src/game/game/WorldEffects.cpp
        src/game/game/PropPictures.cpp
        src/game/game/AttackAlerts.cpp
        src/game/game/GameMenu.cpp
        src/game/game/OrderNotice.cpp
        src/game/game/ResultScreen.cpp
        src/game/game/CommandTooltip.cpp
        src/game/game/GameLogicManager.cpp
        include/core/factory/SceneFacotry.hpp
        include/core/model/Key.hpp
        include/core/model/Event.hpp
        include/core/font/FontMetrics.hpp
        include/core/font/FontTypes.hpp
        include/core/font/FontManager.hpp
        src/core/font/FontManager.cpp
        include/core/model/IElement.hpp
        include/core/model/IGameElement.hpp
        include/core/model/IUIElement.hpp
        include/core/model/AttackSwing.hpp
        include/core/model/Unit.hpp
        include/core/model/components/BuildComponent.hpp
        include/core/model/components/GatherComponent.hpp
        include/core/model/PlayerResourceState.hpp
        include/core/model/PlayerSlot.hpp
        include/core/model/State.hpp
        include/core/model/Data.hpp
        include/core/model/Entity.hpp
        include/core/ui/SelectBox.hpp
        src/core/ui/SelectBox.cpp
        include/core/model/Rect.hpp
        include/core/model/IViewModel.hpp
        include/core/viewmodel/ViewSyncContext.hpp
        include/core/viewmodel/TickInterpolator.hpp
        include/core/viewmodel/HitFlash.hpp
        include/core/model/UnitPanelViewModel.hpp
        include/core/viewmodel/UnitViewModel.hpp
        src/core/model/Unit.cpp
        src/core/model/Unit_Effects.cpp
        src/core/model/Unit_Work.cpp
        src/core/viewmodel/UnitViewModel.cpp
        include/core/map/TileMapSoA.hpp
        include/core/world/GameWorld.hpp
        include/core/world/MatchRecord.hpp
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
        include/core/map/Scenery.hpp
        include/core/map/MapList.hpp
        src/core/map/MapLoader.cpp
        src/core/map/MapList.cpp
        include/core/model/Building.hpp
        include/core/model/Projectile.hpp
        include/core/model/ResourceNode.hpp
        include/core/model/UnitType.hpp
        include/core/viewmodel/BuildingViewModel.hpp
        include/core/viewmodel/ProjectileViewModel.hpp
        include/core/viewmodel/ResourceNodeViewModel.hpp
        include/core/manager/IAudioManager.hpp
)

endif() # NOT RTS_HEADLESS_ONLY (RTS executable sources)

# tmxlite
add_subdirectory(external/tmxlite/tmxlite)

if(MINGW AND TARGET tmxlite)
        target_compile_definitions(tmxlite PRIVATE __NO_MINGW_LFS)
endif()

if(TARGET RTS)
target_include_directories(RTS PRIVATE
        include
        "${CMAKE_BINARY_DIR}/generated"
        external/json
)

# MinGW 헤더는 기본으로 Windows 7 API 까지만 선언한다. 모니터별 DPI 인식에는 10 이 필요하다.
set_source_files_properties(src/platform/win32/Win32Window.cpp PROPERTIES
        COMPILE_DEFINITIONS "_WIN32_WINNT=0x0A00")

# The resource compiler finds the icon from here, and runs again when it changes.
set_source_files_properties(src/platform/win32/game.rc PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}"
        OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/art/ui/game.ico")

target_link_libraries(RTS PRIVATE
        Axiontela::IO
        Axiontela::Task
        Axiontela::Utility
        Sonoryta::Audio
        Graphoryta::Core
        Imagoryta::Imagoryta
        Interforyta::Renderer
        tmxlite
        gdi32
        user32
)
endif()

if(BUILD_TESTING)
        # 모든 헤드리스 테스트 타깃이 공유하는 시뮬레이션 소스. 한 곳에서만 관리한다.
        set(RTS_SIM_SOURCES
                src/core/app/UserSettings.cpp
                src/core/data/DataRegistry.cpp
                src/core/data/DataRegistry_Research.cpp
                src/core/data/DataRegistry_Terrain.cpp
                src/core/manager/CameraManager.cpp
                src/core/manager/PathManager.cpp
                src/core/map/FogOfWar.cpp
                src/core/map/MapLoader.cpp
                src/core/map/MapList.cpp
                src/core/model/Building.cpp
                src/core/model/Projectile.cpp
                src/core/model/ResourceNode.cpp
                src/core/model/Unit.cpp
                src/core/model/Unit_Effects.cpp
                src/core/model/Unit_Work.cpp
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
                src/game/game/GameUIManager_Abilities.cpp
                src/game/game/GameUIManager_Orders.cpp
                src/game/game/GameUIManager_Research.cpp
                src/game/game/GameUIManager_Menu.cpp
                src/game/game/HiddenUnits.cpp
                src/game/game/WorldEffects.cpp
                src/game/game/PropPictures.cpp
                src/game/game/AttackAlerts.cpp
                src/game/game/GameMenu.cpp
                src/game/game/OrderNotice.cpp
                src/game/game/ResultScreen.cpp
                src/game/game/CommandTooltip.cpp
                src/game/game/GameLogicManager.cpp
                src/game/game/systems/AttackRoutePlanner.cpp
                src/game/game/systems/GiveWay.cpp
                src/game/game/systems/StandingCrowd.cpp
                src/game/game/systems/WayOut.cpp
                src/game/game/systems/WorkRoutePlanner.cpp
                src/game/game/systems/CollisionSystem.cpp
                src/game/game/systems/ControlGroupSystem.cpp
                src/game/game/systems/MovementSystem.cpp
                src/game/game/systems/SelectionSystem.cpp
                src/game/game/systems/GameplayQueries.cpp
                src/game/game/systems/EconomySystem.cpp
                src/game/game/systems/ProductionSystem.cpp
                src/game/game/systems/BuildingMendSystem.cpp
                src/game/game/systems/ConstructionSystem.cpp
                src/game/game/systems/AuraSystem.cpp
                src/game/game/systems/ConversionSystem.cpp
                src/game/game/systems/FusionSystem.cpp
                src/game/game/systems/AbilitySystem.cpp
                src/game/game/systems/ResearchSystem.cpp
                src/game/game/systems/SkillSystem.cpp
                src/game/game/systems/RemainsSystem.cpp
                src/game/game/systems/RiftSystem.cpp
                src/game/game/systems/RepairSystem.cpp
                src/game/game/systems/CombatSystem.cpp
                src/game/game/systems/UnitOrderSystem.cpp
                src/game/game/systems/AiController.cpp
                src/game/game/systems/AiController_Research.cpp
                src/game/game/systems/MatchRules.cpp
                src/game/game/systems/FeedbackSystem.cpp
                src/game/game/systems/MatchSnapshot.cpp
                src/game/lobby/LobbyUIManager.cpp
                src/game/lobby/MapChooser.cpp
        )

        # Compiled once, linked into each test executable.
        add_library(rts_sim STATIC ${RTS_SIM_SOURCES})
        target_include_directories(rts_sim PUBLIC
                include
                "${CMAKE_BINARY_DIR}/generated"
                external/json
        )
        # Core/game code has no window, render or audio dependency.
        target_link_libraries(rts_sim PUBLIC
                Axiontela::IO
                Axiontela::Task
                Axiontela::Utility
                tmxlite
        )

        # L2 — 런타임 계약 (그래픽 없는 검사). docs/10-TESTING.md
        add_executable(rts_headless_smoke tests/rts_headless_smoke.cpp)
        target_link_libraries(rts_headless_smoke PRIVATE rts_sim)
        add_test(NAME rts_headless_smoke COMMAND rts_headless_smoke)

        # Gameplay scenario tests driven through SimHarness (tests/sim).
        add_executable(rts_sim_scenarios tests/rts_sim_scenarios.cpp)
        target_include_directories(rts_sim_scenarios PRIVATE tests)
        target_compile_definitions(rts_sim_scenarios PRIVATE
                RTS_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
        target_link_libraries(rts_sim_scenarios PRIVATE rts_sim)
        add_test(NAME rts_sim_scenarios COMMAND rts_sim_scenarios)

        # Units that only the data knows, from the map to the screen.
        add_executable(rts_data_units tests/rts_data_units.cpp)
        target_include_directories(rts_data_units PRIVATE tests)
        target_link_libraries(rts_data_units PRIVATE rts_sim)
        add_test(NAME rts_data_units COMMAND rts_data_units)

        # The same for buildings.
        add_executable(rts_data_buildings tests/rts_data_buildings.cpp)
        target_include_directories(rts_data_buildings PRIVATE tests)
        target_link_libraries(rts_data_buildings PRIVATE rts_sim)
        add_test(NAME rts_data_buildings COMMAND rts_data_buildings)

        # Humans and orcs of the shipped data: what each builds, and that a match keeps its races.
        add_executable(rts_races tests/rts_races.cpp)
        target_include_directories(rts_races PRIVATE tests)
        target_link_libraries(rts_races PRIVATE rts_sim)
        add_test(NAME rts_races COMMAND rts_races)

        # Healing and auras of the shipped data, alone, in a fight, and through saves and replays.
        add_executable(rts_abilities tests/rts_abilities.cpp)
        target_include_directories(rts_abilities PRIVATE tests)
        target_link_libraries(rts_abilities PRIVATE rts_sim)
        add_test(NAME rts_abilities COMMAND rts_abilities)

        # Units that fly: movement, who can hit them, saves and replays, and the computer's answer.
        add_executable(rts_air tests/rts_air.cpp)
        target_include_directories(rts_air PRIVATE tests)
        target_link_libraries(rts_air PRIVATE rts_sim)
        add_test(NAME rts_air COMMAND rts_air)

        # Attacking someone who walks away: who is hit, how often, and who gets away.
        add_executable(rts_chase tests/rts_chase.cpp)
        target_include_directories(rts_chase PRIVATE tests)
        target_link_libraries(rts_chase PRIVATE rts_sim)
        add_test(NAME rts_chase COMMAND rts_chase)

        # No starting place is better than another: bases, exits and rally spots turn with the map.
        add_executable(rts_seats tests/rts_seats.cpp)
        target_include_directories(rts_seats PRIVATE tests)
        target_link_libraries(rts_seats PRIVATE rts_sim)
        add_test(NAME rts_seats COMMAND rts_seats)

        # Mana veins and the mines on them, through saves, and the computer that builds them.
        add_executable(rts_mana tests/rts_mana.cpp)
        target_include_directories(rts_mana PRIVATE tests)
        target_link_libraries(rts_mana PRIVATE rts_sim)
        add_test(NAME rts_mana COMMAND rts_mana)

        # The new humans: recruits that become other soldiers, and their skills
        add_executable(rts_humans tests/rts_humans.cpp)
        target_include_directories(rts_humans PRIVATE tests)
        target_link_libraries(rts_humans PRIVATE rts_sim)
        add_test(NAME rts_humans COMMAND rts_humans)

        # The monsters: hunting together, two of one order, poison, slowness and stuns
        add_executable(rts_monsters tests/rts_monsters.cpp)
        target_include_directories(rts_monsters PRIVATE tests)
        target_link_libraries(rts_monsters PRIVATE rts_sim)
        add_test(NAME rts_monsters COMMAND rts_monsters)

        # The dwarves: other equipment, repairs, and what machines do once they stand
        add_executable(rts_dwarves tests/rts_dwarves.cpp)
        target_include_directories(rts_dwarves PRIVATE tests)
        target_link_libraries(rts_dwarves PRIVATE rts_sim)
        add_test(NAME rts_dwarves COMMAND rts_dwarves)

        # The undead: what becomes of those who fell, soldiers for a moment, and blood
        add_executable(rts_undead tests/rts_undead.cpp)
        target_include_directories(rts_undead PRIVATE tests)
        target_link_libraries(rts_undead PRIVATE rts_sim)
        add_test(NAME rts_undead COMMAND rts_undead)

        # What the races do in different ways: repair of buildings, healing, gathering
        add_executable(rts_race_ways tests/rts_race_ways.cpp)
        target_include_directories(rts_race_ways PRIVATE tests)
        target_link_libraries(rts_race_ways PRIVATE rts_sim)
        add_test(NAME rts_race_ways COMMAND rts_race_ways)

        # The demons: pacts, the throne that calls them in, and rifts
        add_executable(rts_demons tests/rts_demons.cpp)
        target_include_directories(rts_demons PRIVATE tests)
        target_link_libraries(rts_demons PRIVATE rts_sim)
        add_test(NAME rts_demons COMMAND rts_demons)

        add_executable(rts_skills tests/rts_skills.cpp)
        target_include_directories(rts_skills PRIVATE tests)
        target_link_libraries(rts_skills PRIVATE rts_sim)
        add_test(NAME rts_skills COMMAND rts_skills)

        add_executable(rts_research tests/rts_research.cpp)
        target_include_directories(rts_research PRIVATE tests)
        target_link_libraries(rts_research PRIVATE rts_sim)
        add_test(NAME rts_research COMMAND rts_research)

        # The fairies: spirits that fuse and part, light, healing, and what spirits do around them
        add_executable(rts_fairies tests/rts_fairies.cpp)
        target_include_directories(rts_fairies PRIVATE tests)
        target_link_libraries(rts_fairies PRIVATE rts_sim)
        add_test(NAME rts_fairies COMMAND rts_fairies)

        # Soldiers of the AI carry out the order they got instead of being called back.
        add_executable(rts_ai tests/rts_ai.cpp)
        target_include_directories(rts_ai PRIVATE tests)
        target_link_libraries(rts_ai PRIVATE rts_sim)
        add_test(NAME rts_ai COMMAND rts_ai)
        # Repairs, sites that their builder left, and what buildings show.
        add_executable(rts_buildings tests/rts_buildings.cpp)
        target_include_directories(rts_buildings PRIVATE tests)
        target_compile_definitions(rts_buildings PRIVATE
                RTS_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
        target_link_libraries(rts_buildings PRIVATE rts_sim)
        add_test(NAME rts_buildings COMMAND rts_buildings)

        # What is drawn over what, and how high shots and flashes are.
        add_executable(rts_drawing tests/rts_drawing.cpp)
        target_include_directories(rts_drawing PRIVATE tests)
        target_compile_definitions(rts_drawing PRIVATE
                RTS_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
        target_link_libraries(rts_drawing PRIVATE rts_sim)
        add_test(NAME rts_drawing COMMAND rts_drawing)

        # How large buildings, resources and the HUD are, and that the rules do not notice.
        add_executable(rts_readability tests/rts_readability.cpp)
        target_include_directories(rts_readability PRIVATE tests)
        target_compile_definitions(rts_readability PRIVATE
                RTS_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
        target_link_libraries(rts_readability PRIVATE rts_sim)
        add_test(NAME rts_readability COMMAND rts_readability)

        # What the result screen says about the match.
        add_executable(rts_match_record tests/rts_match_record.cpp)
        target_include_directories(rts_match_record PRIVATE tests)
        target_compile_definitions(rts_match_record PRIVATE
                RTS_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
        target_link_libraries(rts_match_record PRIVATE rts_sim)
        add_test(NAME rts_match_record COMMAND rts_match_record)

        # The game speed, with the real logic thread.
        add_executable(rts_game_speed tests/rts_game_speed.cpp src/core/thread/LogicThread.cpp)
        target_link_libraries(rts_game_speed PRIVATE rts_sim)
        add_test(NAME rts_game_speed COMMAND rts_game_speed)
        # It measures time, which other tests at the same moment would spoil.
        set_tests_properties(rts_game_speed PROPERTIES RUN_SERIAL TRUE)

        # The lobby and the choice of a map.
        add_executable(rts_lobby tests/rts_lobby.cpp)
        target_link_libraries(rts_lobby PRIVATE rts_sim)
        add_test(NAME rts_lobby COMMAND rts_lobby)

        # A map with four places, and who plays against whom on it.
        add_executable(rts_hills tests/rts_hills.cpp)
        target_include_directories(rts_hills PRIVATE tests)
        target_link_libraries(rts_hills PRIVATE rts_sim)
        add_test(NAME rts_hills COMMAND rts_hills)

        add_executable(rts_four_players tests/rts_four_players.cpp)
        target_include_directories(rts_four_players PRIVATE tests)
        target_link_libraries(rts_four_players PRIVATE rts_sim)
        add_test(NAME rts_four_players COMMAND rts_four_players)

        # The kinds of land and the props of a map.
        add_executable(rts_terrain tests/rts_terrain.cpp)
        target_link_libraries(rts_terrain PRIVATE rts_sim)
        add_test(NAME rts_terrain COMMAND rts_terrain)

        # What the command card says about its buttons.
        add_executable(rts_command_card tests/rts_command_card.cpp)
        target_include_directories(rts_command_card PRIVATE tests)
        target_compile_definitions(rts_command_card PRIVATE
                RTS_SOURCE_DIR="${CMAKE_SOURCE_DIR}/src"
                RTS_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
        target_link_libraries(rts_command_card PRIVATE rts_sim)
        add_test(NAME rts_command_card COMMAND rts_command_card)

        # 결정론 회귀 하네스이자 미래의 워크샵 맵 검증 도구. docs/10-TESTING.md L3
        add_executable(rts_sim_check tests/rts_sim_check.cpp)
        target_link_libraries(rts_sim_check PRIVATE rts_sim)

        set(RTS_GOLDEN_PORTFOLIO "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/portfolio.json")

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

# Windows runtime DLLs (tmxlite when shared, MinGW runtime) must sit beside
# every executable that links them: the game and each headless test.
set(RTS_RUNTIME_TARGETS)
foreach(RTS_EXE_TARGET RTS rts_headless_smoke rts_sim_scenarios rts_data_units rts_data_buildings rts_races rts_abilities rts_air rts_chase rts_seats rts_mana rts_humans rts_monsters rts_fairies rts_dwarves rts_undead rts_demons rts_race_ways rts_skills rts_research rts_ai rts_buildings rts_drawing rts_readability rts_command_card rts_match_record rts_game_speed rts_lobby rts_terrain rts_hills rts_four_players rts_sim_check)
        if(TARGET ${RTS_EXE_TARGET})
                list(APPEND RTS_RUNTIME_TARGETS ${RTS_EXE_TARGET})
        endif()
endforeach()

get_target_property(RTS_TMXLITE_TYPE tmxlite TYPE)
if(WIN32 AND RTS_TMXLITE_TYPE STREQUAL "SHARED_LIBRARY")
        foreach(RTS_EXE_TARGET ${RTS_RUNTIME_TARGETS})
                add_custom_command(TARGET ${RTS_EXE_TARGET} POST_BUILD
                        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        $<TARGET_FILE:tmxlite>
                        $<TARGET_FILE_DIR:${RTS_EXE_TARGET}>
                )
        endforeach()
endif()

if(MINGW)
        foreach(RTS_RUNTIME_DLL libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
                if(EXISTS "${RTS_MINGW_RUNTIME_DIR}/${RTS_RUNTIME_DLL}")
                        foreach(RTS_EXE_TARGET ${RTS_RUNTIME_TARGETS})
                                add_custom_command(TARGET ${RTS_EXE_TARGET} POST_BUILD
                                        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                                        "${RTS_MINGW_RUNTIME_DIR}/${RTS_RUNTIME_DLL}"
                                        $<TARGET_FILE_DIR:${RTS_EXE_TARGET}>
                                )
                        endforeach()
                endif()
        endforeach()
endif()
