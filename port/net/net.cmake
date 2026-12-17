# The network game (port/docs/netcode.md): ENet, vendored, and the netcode's parts without the game, with their tests
# (ctest -L net). Included before the game's compile options: these are plain C and C++.
set(NET ${CMAKE_CURRENT_LIST_DIR})

# ENet 1.3.18 as upstream's master has it (5a9c537), plain C, with what its configure finds on Linux and macOS
file(GLOB enet_src ${NET}/enet/*.c)
add_library(enet STATIC ${enet_src})
target_include_directories(enet PUBLIC ${NET}/enet/include)
target_compile_options(enet PRIVATE ${arch_flags} -w)
target_compile_definitions(enet PRIVATE HAS_OFFSETOF=1)
if(WIN32)
    target_link_libraries(enet PUBLIC ws2_32 winmm)
else()
    target_compile_definitions(enet PRIVATE HAS_SOCKLEN_T=1 HAS_POLL=1 HAS_FCNTL=1 HAS_MSGHDR_FLAGS=1 HAS_GETADDRINFO=1
        HAS_GETNAMEINFO=1 HAS_INET_PTON=1 HAS_INET_NTOP=1)
endif()

file(GLOB net_core_src ${NET}/core/*.cpp)
file(GLOB net_transport_src ${NET}/transport/*.cpp)

# The netcode's tests: no game, no SDL3 (GTA2_GAME=OFF configures only these)
add_executable(test_core ${NET}/tests/test_core.cpp ${net_core_src} ${NET}/../src/cd_scripts.cpp ${NET}/../src/script_versions.cpp ${NET}/../src/script_versions_data.cpp)
add_executable(test_encoder ${NET}/tests/test_encoder.cpp ${net_core_src})
add_executable(test_transport ${NET}/tests/test_transport.cpp ${net_transport_src} ${net_core_src})
target_link_libraries(test_transport PRIVATE enet)
add_executable(test_bot ${NET}/tests/test_bot.cpp ${NET}/session/bot_nav.cpp)
add_executable(test_rounds ${NET}/tests/test_rounds.cpp ${NET}/session/round_flow.cpp)
add_executable(test_link_warning ${NET}/tests/test_link_warning.cpp ${NET}/session/link_warning.cpp)
add_executable(test_pacing ${NET}/tests/test_pacing.cpp ${NET}/session/pacing.cpp)
target_compile_definitions(test_core PRIVATE NET_TESTDATA="${NET}/testdata")
set(net_tests test_core test_encoder test_transport test_bot test_rounds test_link_warning test_pacing)
foreach(t ${net_tests})
    target_compile_options(${t} PRIVATE ${arch_flags})
    target_link_options(${t} PRIVATE ${arch_flags})
    add_test(NAME ${t} COMMAND ${t})
    set_tests_properties(${t} PROPERTIES LABELS net)
    if(WIN32)
        target_link_options(${t} PRIVATE -static)
    endif()
endforeach()

# The test map's script compiler (scripts/mis2scr.py), if there is a Python
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME test_mis2scr COMMAND Python3::Interpreter ${NET}/tests/test_mis2scr.py)
    set_tests_properties(test_mis2scr PROPERTIES LABELS net)
endif()

# The rest is the game's: built into it with the game's flags (CMakeLists.txt). Its own NetPlay and NetUi stand in for
# the game's DirectPlay ones (engine/netplay.cpp).
file(GLOB_RECURSE net_game_src ${NET}/*.cpp)
list(FILTER net_game_src EXCLUDE REGEX "/(tests|enet)/")
