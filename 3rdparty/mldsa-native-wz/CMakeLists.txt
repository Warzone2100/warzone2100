# mldsa-native (the submodule beside this directory): ML-DSA-65 only, with the portable C backend
# (see wz2100_mldsa_config.h)
set(MLDSA_NATIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../mldsa-native/mldsa")
find_package(Sodium 1.0.16 REQUIRED)
add_library(mldsa-native STATIC "${MLDSA_NATIVE_DIR}/mldsa_native.h" "${MLDSA_NATIVE_DIR}/mldsa_native.c" "wz2100_mldsa_config.h")
target_include_directories(mldsa-native PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${MLDSA_NATIVE_DIR}")
target_compile_definitions(mldsa-native PUBLIC "MLD_CONFIG_FILE=\"wz2100_mldsa_config.h\"")
target_link_libraries(mldsa-native PRIVATE unofficial-sodium::sodium)
