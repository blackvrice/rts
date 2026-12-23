# blackvrice SDK 연결 — docs/adr/0011-blackvrice-sdks.md
#
# SDK 바이너리 패키지는 windows-x64-msvc 뿐이고 이 게임은 MinGW 로 빌드하므로
# **소스로** 받아 같은 컴파일러로 빌드한다. 버전은 커밋 해시로 고정한다.
#
# 네트워크 없이, 또는 SDK 를 함께 고치면서 빌드하려면 CMake 표준 변수로 로컬 체크아웃을 가리킨다:
#   -D FETCHCONTENT_SOURCE_DIR_AXIONTELA=E:/source/Axiontela
#   -D FETCHCONTENT_SOURCE_DIR_SONORYTA=E:/source/Sonoryta

include(FetchContent)

# 이 게임이 쓰는 모듈만 빌드한다 (SDK 의 테스트 · 예제 · 설치 규칙은 뺀다)
set(AXIONTELA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(AXIONTELA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(AXIONTELA_INSTALL OFF CACHE BOOL "" FORCE)
set(SONORYTA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SONORYTA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SONORYTA_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(SONORYTA_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(axiontela
        GIT_REPOSITORY https://github.com/blackvrice/Axiontela.git
        GIT_TAG 71d0fc53f20bbe2213e42bd7e3ce809be7a7c9d1 # v0.3.0
        EXCLUDE_FROM_ALL
)
FetchContent_Declare(sonoryta
        GIT_REPOSITORY https://github.com/blackvrice/Sonoryta.git
        GIT_TAG 8652cacd45df433d3eaa2c60ccef83390b377f52 # v0.1.0
        EXCLUDE_FROM_ALL
)

# 순서가 중요하다: Sonoryta 는 Axiontela::Base 타깃이 이미 있으면 그것을 그대로 쓴다.
# 먼저 만들지 않으면 잠금 파일의 MSVC 패키지를 받으려 한다.
FetchContent_MakeAvailable(axiontela)

# 시뮬레이션 테스트만 빌드할 때는 여기까지면 충분하다. 나머지는 창 · 렌더 · 오디오 SDK 다.
if(RTS_HEADLESS_ONLY)
        return()
endif()

FetchContent_MakeAvailable(sonoryta)

# ── 창 · 렌더 · UI (docs/adr/0012-interforyta-renderer.md) ──
set(GRAPHORYTA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GRAPHORYTA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(IMAGORYTA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(IMAGORYTA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(IMAGORYTA_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(IMAGORYTA_INSTALL OFF CACHE BOOL "" FORCE)
set(INTERFORYTA_BUILD_RENDERER ON CACHE BOOL "" FORCE)
# EXTERNAL: 아래에서 먼저 만든 Graphoryta::Core 를 게임과 UI 렌더러가 함께 쓴다.
set(INTERFORYTA_GRAPHORYTA_MODE EXTERNAL CACHE STRING "" FORCE)

FetchContent_Declare(graphoryta
        GIT_REPOSITORY https://github.com/blackvrice/Graphoryta.git
        GIT_TAG e0c44ed40fb2d7b05600b135d08b0a34f55a1556 # v0.3.1
        # 저장소의 벤치마크 보고서 경로가 Windows 의 260자 제한을 넘는다.
        GIT_CONFIG core.longpaths=true
        # GCC 는 반환형이 auto 인 함수의 재귀 사용을 거부한다. 상류에 반영되면 지운다.
        PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_LIST_DIR}/patches/graphoryta-gcc.cmake
        EXCLUDE_FROM_ALL
)
FetchContent_Declare(imagoryta
        GIT_REPOSITORY https://github.com/blackvrice/Imagoryta.git
        GIT_TAG b15c3e7b09ddadd91062e227a982f5c1913567f7 # v0.1.0
        EXCLUDE_FROM_ALL
)
FetchContent_Declare(interforyta
        GIT_REPOSITORY https://github.com/blackvrice/Interforyta.git
        GIT_TAG 23b484f962d8cb8227bde7654be31bafcabe0b26 # v1.3.0
        GIT_CONFIG core.longpaths=true
        EXCLUDE_FROM_ALL
)

# Interforyta 는 테스트 여부를 BUILD_TESTING 으로만 정한다. 같은 이름의 일반 변수로
# 이 구간에서만 가려서, 게임 자신의 테스트 설정(캐시 값)은 건드리지 않는다.
set(BUILD_TESTING OFF)
FetchContent_MakeAvailable(graphoryta)
FetchContent_MakeAvailable(imagoryta)
FetchContent_MakeAvailable(interforyta)
unset(BUILD_TESTING)
