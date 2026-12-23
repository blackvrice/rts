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
FetchContent_MakeAvailable(sonoryta)
