# D3D12.cpp 의 State::failure 는 반환형이 auto 인데 본문이 자신을 다시 참조한다.
# MSVC 는 받아 주지만 GCC 는 오류로 본다. 실제 반환형을 적어 준다.
# 작업 디렉터리는 FetchContent 가 받은 소스 폴더다. 이미 고쳐져 있으면 아무것도 하지 않는다.
set(file "src/backends/d3d12/D3D12.cpp")
file(READ "${file}" source)
string(REPLACE
        "auto failure(HRESULT code,std::string operation) {"
        "std::unexpected<Error> failure(HRESULT code,std::string operation) {"
        patched "${source}")
if(NOT patched STREQUAL source)
        file(WRITE "${file}" "${patched}")
endif()
