add_library(perfect_hash_new INTERFACE)
target_include_directories(perfect_hash_new INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(perfect_hash_new INTERFACE cxx_std_23)

if(PH_BUILD_TESTS)
    add_executable(perfect_hash_new_tests tests/main.cpp)
    target_link_libraries(perfect_hash_new_tests PRIVATE perfect_hash_new)
    add_test(NAME perfect_hash_new_tests COMMAND perfect_hash_new_tests)
endif()
