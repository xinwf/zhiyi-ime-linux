cmake_minimum_required(VERSION 3.15)
project(zhiyi-ime VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(GNUInstallDirs)
include(CTest)
find_package(Python3 COMPONENTS Interpreter REQUIRED)

# The Fcitx 4 SDK is unpacked into .deps/sysroot by scripts/fetch-sdk.sh so a
# build needs no root privileges. On a machine with libfcitx-dev installed
# system-wide, point ZHIYI_FCITX_SYSROOT at / instead.
set(ZHIYI_FCITX_SYSROOT "${CMAKE_SOURCE_DIR}/.deps/sysroot" CACHE PATH
    "Root containing usr/include/fcitx and the Fcitx 4 link stubs")
set(FCITX4_INCLUDE_DIR "${ZHIYI_FCITX_SYSROOT}/usr/include")
set(FCITX4_LIBRARY_DIR "${ZHIYI_FCITX_SYSROOT}/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}")

# ---- Framework selection ----------------------------------------------------
# The project ships the same engine for both input method frameworks. By
# default (AUTO) every addon is built for which the host provides a usable
# SDK: an addon is only built when its framework can be found, so an fcitx5
# machine builds the fcitx5 addon and an fcitx4 machine keeps building the
# fcitx4 one. Force a side with ON/OFF to override detection.
set(ZHIYI_ENABLE_FCITX4 "AUTO" CACHE STRING "Build the Fcitx 4 addon: AUTO/ON/OFF")
set(ZHIYI_ENABLE_FCITX5 "AUTO" CACHE STRING "Build the Fcitx 5 addon: AUTO/ON/OFF")
set_property(CACHE ZHIYI_ENABLE_FCITX4 PROPERTY STRINGS AUTO ON OFF)
set_property(CACHE ZHIYI_ENABLE_FCITX5 PROPERTY STRINGS AUTO ON OFF)

# Fcitx 4 detection: headers in the fetched sysroot or on the system.
set(ZHIYI_FCITX4_FOUND FALSE)
if(EXISTS "${FCITX4_INCLUDE_DIR}/fcitx/ime.h")
    set(ZHIYI_FCITX4_FOUND TRUE)
elseif(EXISTS "/usr/include/fcitx/ime.h")
    set(ZHIYI_FCITX4_FOUND TRUE)
    set(FCITX4_INCLUDE_DIR "/usr/include")
    if(NOT EXISTS "${FCITX4_LIBRARY_DIR}")
        set(FCITX4_LIBRARY_DIR "/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}")
    endif()
endif()

# Fcitx 5 detection: distro dev packages (libfcitx5core-dev) or the same
# fetched sysroot. Old fcitx5 snapshots without CMake package support are
# treated as "not available" so AUTO keeps the Fcitx 4 build on such hosts.
set(ZHIYI_FCITX5_SYSROOT "${CMAKE_SOURCE_DIR}/.deps/sysroot" CACHE PATH
    "Root containing usr/include/Fcitx5 (scripts/fetch-sdk.sh)")
set(ZHIYI_FCITX5_FOUND FALSE)
if(NOT "${ZHIYI_ENABLE_FCITX5}" STREQUAL "OFF")
    if(EXISTS "${ZHIYI_FCITX5_SYSROOT}/usr")
        # Only use the fetched sysroot when it actually contains the shared
        # libraries (a partial/interrupted fetch leaves dangling symlinks and
        # its CMake package files fail hard on missing imported targets).
        set(_zhiyi_fcitx5_sysroot_usable FALSE)
        file(GLOB _zhiyi_fcitx5_core_libs
            "${ZHIYI_FCITX5_SYSROOT}/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}/libFcitx5Core.so.*")
        foreach(_lib ${_zhiyi_fcitx5_core_libs})
            if(EXISTS "${_lib}" AND NOT IS_SYMLINK "${_lib}")
                set(_zhiyi_fcitx5_sysroot_usable TRUE)
            endif()
        endforeach()
        if(_zhiyi_fcitx5_sysroot_usable)
            # Make any CMake packages unpacked by fetch-sdk.sh (e.g.
            # Fcitx5Core / Fcitx5Module on hosts without the distro dev
            # packages) discoverable.
            list(APPEND CMAKE_PREFIX_PATH "${ZHIYI_FCITX5_SYSROOT}/usr")
        endif()
    endif()
    find_package(Fcitx5Core QUIET)
    set(ZHIYI_FCITX5_FOUND ${Fcitx5Core_FOUND})
    # Optional: fcitx5's testfrontend module enables the in-process end-to-end
    # test of the fcitx5 addon (tools/zhiyi_fcitx5_test.cpp).
    if(Fcitx5Core_FOUND)
        find_package(Fcitx5Module QUIET COMPONENTS TestFrontend)
    endif()
endif()

macro(zhiyi_resolve_framework OPTION FOUND ERROR_HINT)
    if("${${OPTION}}" STREQUAL "AUTO")
        if(${FOUND})
            set(${OPTION} ON)
        else()
            set(${OPTION} OFF)
        endif()
    elseif(${OPTION} AND NOT ${FOUND})
        message(FATAL_ERROR "${ERROR_HINT}")
    endif()
endmacro()

zhiyi_resolve_framework(ZHIYI_ENABLE_FCITX4 ZHIYI_FCITX4_FOUND
    "ZHIYI_ENABLE_FCITX4=ON but Fcitx 4 headers not found. Run: bash scripts/fetch-sdk.sh")
zhiyi_resolve_framework(ZHIYI_ENABLE_FCITX5 ZHIYI_FCITX5_FOUND
    "ZHIYI_ENABLE_FCITX5=ON but Fcitx5Core was not found. Install libfcitx5core-dev or run: bash scripts/fetch-sdk.sh")
if(NOT ZHIYI_ENABLE_FCITX4 AND NOT ZHIYI_ENABLE_FCITX5)
    message(FATAL_ERROR
        "Neither Fcitx 4 nor Fcitx 5 SDK was found.\n"
        "  Fcitx 4: bash scripts/fetch-sdk.sh (or install fcitx-libs-dev)\n"
        "  Fcitx 5: install libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev")
endif()
message(STATUS "Zhiyi IME front ends: Fcitx4=${ZHIYI_ENABLE_FCITX4} Fcitx5=${ZHIYI_ENABLE_FCITX5}")

# ---- Runtime dictionaries, generated from the upstream SQLite word list ----
set(ZHIYI_GENERATED_DATA "${CMAKE_BINARY_DIR}/data")
set(ZHIYI_DICT_FILES
    "${ZHIYI_GENERATED_DATA}/zhiyi.dict.bin"
    "${ZHIYI_GENERATED_DATA}/zhiyi.short.bin"
    "${ZHIYI_GENERATED_DATA}/zhiyi.syllables"
)
add_custom_command(
    OUTPUT ${ZHIYI_DICT_FILES}
    COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_SOURCE_DIR}/scripts/build_dictionary.py"
            --source "${CMAKE_SOURCE_DIR}/vendor/data/pinyin.dict.db.zip"
            --output-dir "${ZHIYI_GENERATED_DATA}"
            --additions "${CMAKE_SOURCE_DIR}/vendor/data/pinyin_additions.tsv"
            --letter-words "${CMAKE_SOURCE_DIR}/vendor/data/pinyin_letter_words.tsv"
            --repair-script "${CMAKE_SOURCE_DIR}/scripts/repair_pinyin_dictionary.py"
            --quiet
    DEPENDS "${CMAKE_SOURCE_DIR}/scripts/build_dictionary.py"
            "${CMAKE_SOURCE_DIR}/scripts/repair_pinyin_dictionary.py"
            "${CMAKE_SOURCE_DIR}/vendor/data/pinyin.dict.db.zip"
            "${CMAKE_SOURCE_DIR}/vendor/data/pinyin_additions.tsv"
            "${CMAKE_SOURCE_DIR}/vendor/data/pinyin_letter_words.tsv"
    COMMENT "Generating Linux runtime dictionaries from the upstream lexicon"
    VERBATIM
)
add_custom_target(zhiyi-dictionaries ALL DEPENDS ${ZHIYI_DICT_FILES})
file(MAKE_DIRECTORY "${ZHIYI_GENERATED_DATA}/schemas")
foreach(DATA_FILE punctuation.json symbols.json english.words.tsv uv_chars.tsv)
    configure_file("${CMAKE_SOURCE_DIR}/vendor/data/${DATA_FILE}"
        "${ZHIYI_GENERATED_DATA}/${DATA_FILE}" COPYONLY)
endforeach()
file(GLOB ZHIYI_SCHEMA_FILES "${CMAKE_SOURCE_DIR}/vendor/schemas/*.json")
foreach(SCHEMA_FILE ${ZHIYI_SCHEMA_FILES})
    get_filename_component(SCHEMA_NAME "${SCHEMA_FILE}" NAME)
    configure_file("${SCHEMA_FILE}" "${ZHIYI_GENERATED_DATA}/schemas/${SCHEMA_NAME}" COPYONLY)
endforeach()

# ---- Framework-independent engine ----
add_library(zhiyi-core STATIC
    src/core/config.cpp
    src/core/dictionary.cpp
    src/core/pinyin.cpp
    src/core/engine.cpp
    src/core/text_util.cpp
    src/core/punctuation.cpp
    src/core/phrases.cpp
    src/core/symbols.cpp
    src/core/glossary.cpp
    src/core/next_words.cpp
    src/core/u_mode.cpp
    src/core/v_mode.cpp
)
set_target_properties(zhiyi-core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(zhiyi-core PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/vendor/include"
)
target_compile_options(zhiyi-core PRIVATE -Wall -Wextra -Wno-unused-parameter)

# ---- Headless verification tool ----
add_executable(zhiyi-query tools/query.cpp)
target_link_libraries(zhiyi-query PRIVATE zhiyi-core)
add_dependencies(zhiyi-query zhiyi-dictionaries)

# ---- Fcitx 4 input method addon ----
if(ZHIYI_ENABLE_FCITX4)
    add_library(zhiyi-addon MODULE src/fcitx/zhiyi_addon.cpp)
    set_target_properties(zhiyi-addon PROPERTIES
        PREFIX ""
        OUTPUT_NAME "fcitx-zhiyi"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/addon"
    )
    target_include_directories(zhiyi-addon SYSTEM PRIVATE
        "${FCITX4_INCLUDE_DIR}"
        "${CMAKE_SOURCE_DIR}/vendor/include"
    )
    target_include_directories(zhiyi-addon PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_compile_definitions(zhiyi-addon PRIVATE
        ZHIYI_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/zhiyi/data"
    )
    target_link_directories(zhiyi-addon PRIVATE "${FCITX4_LIBRARY_DIR}")
    target_link_libraries(zhiyi-addon PRIVATE zhiyi-core fcitx-core fcitx-config fcitx-utils)
    target_compile_options(zhiyi-addon PRIVATE -Wall -Wextra -Wno-unused-parameter
        -fvisibility=hidden)
    add_dependencies(zhiyi-addon zhiyi-dictionaries)
endif()

# ---- Fcitx 5 input method addon ----
if(ZHIYI_ENABLE_FCITX5)
    add_library(zhiyi-addon-fcitx5 MODULE src/fcitx5/zhiyi_addon.cpp)
    set_target_properties(zhiyi-addon-fcitx5 PROPERTIES
        PREFIX ""
        OUTPUT_NAME "libzhiyi"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fcitx5"
    )
    target_include_directories(zhiyi-addon-fcitx5 PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_compile_definitions(zhiyi-addon-fcitx5 PRIVATE
        ZHIYI_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/zhiyi/data"
    )
    target_link_libraries(zhiyi-addon-fcitx5 PRIVATE Fcitx5::Core zhiyi-core)
    # Fcitx 5.1.19+ public headers use std::span and require C++20.
    if(Fcitx5Core_VERSION VERSION_GREATER_EQUAL 5.1.19)
        target_compile_features(zhiyi-addon-fcitx5 PRIVATE cxx_std_20)
    endif()
    target_compile_options(zhiyi-addon-fcitx5 PRIVATE -Wall -Wextra
        -Wno-unused-parameter -fvisibility=hidden)
    add_dependencies(zhiyi-addon-fcitx5 zhiyi-dictionaries)
endif()

# ---- Tests ----
if(BUILD_TESTING)
    if(ZHIYI_ENABLE_FCITX4)
        # ABI contract test: FcitxCandidateWordFree frees strWord/strExtra/priv.
        add_executable(zhiyi-candidate-abi-test tools/candidate_abi_test.cpp)
        target_include_directories(zhiyi-candidate-abi-test SYSTEM PRIVATE
            "${FCITX4_INCLUDE_DIR}")
        target_include_directories(zhiyi-candidate-abi-test PRIVATE
            "${CMAKE_SOURCE_DIR}/src/fcitx")
        target_link_directories(zhiyi-candidate-abi-test PRIVATE
            "${FCITX4_LIBRARY_DIR}")
        target_link_libraries(zhiyi-candidate-abi-test PRIVATE
            fcitx-core fcitx-config fcitx-utils)
        add_test(NAME fcitx_candidate_abi COMMAND zhiyi-candidate-abi-test)
        # On hosts without a system-wide fcitx4 runtime (link-and-test against
        # the fetched sysroot), libfcitx-core's own dependencies must be
        # resolvable too; RUNPATH does not apply to transitive lookups.
        if(NOT EXISTS "/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}/libfcitx-core.so.0")
            set_tests_properties(fcitx_candidate_abi PROPERTIES ENVIRONMENT
                "LD_LIBRARY_PATH=${FCITX4_LIBRARY_DIR}")
        endif()
    endif()

    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/test-config/zhiyi")
    set(ZHIYI_QUERY_ENV "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-config")

    add_test(NAME dictionary_pinyin
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys nihao --expect "你好")
    set_tests_properties(dictionary_pinyin PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME dictionary_sentence
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys woaini --expect "我爱你")
    set_tests_properties(dictionary_sentence PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME dictionary_initials
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "nh\\N" --expect "你好")
    set_tests_properties(dictionary_initials PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME backspace_and_commit
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "nihao\\B\\B\\S" --expect "你好")
    set_tests_properties(backspace_and_commit PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME commit_first_candidate
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "nihao\\S" --expect-commit "你好")
    set_tests_properties(commit_first_candidate PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME chinese_punctuation
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "," --expect-commit "，")
    set_tests_properties(chinese_punctuation PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME select_by_digit
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "nihao1" --expect-commit "你好")
    set_tests_properties(select_by_digit PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    # English mode must emit verbatim ASCII: fcitx's global fcitx-punc module
    # otherwise converts ',' to '，' regardless of the IME's English state.
    add_test(NAME english_mode_punctuation
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "\\T," --expect-commit ",")
    set_tests_properties(english_mode_punctuation PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME english_mode_ascii
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "\\Tabc.1" --expect-commit "abc.1")
    set_tests_properties(english_mode_ascii PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME punctuation_round_trip
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "\\T,\\T," --expect-commit ",，")
    set_tests_properties(punctuation_round_trip PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")

    # ---- Batch 1-3 feature tests ----
    foreach(CFG fuzzy shuangpin shoudao autopair)
        file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/test-config-${CFG}/zhiyi")
    endforeach()
    file(WRITE "${CMAKE_BINARY_DIR}/test-config-fuzzy/zhiyi/config.json"
        "{\"fuzzy\": 17}")
    file(WRITE "${CMAKE_BINARY_DIR}/test-config-shuangpin/zhiyi/config.json"
        "{\"shuangpin\": \"xiaohe\"}")
    file(WRITE "${CMAKE_BINARY_DIR}/test-config-shoudao/zhiyi/config.json"
        "{\"shuangpin\": \"shoudao\"}")
    file(WRITE "${CMAKE_BINARY_DIR}/test-config-autopair/zhiyi/config.json"
        "{\"auto_pair\": true}")

    add_test(NAME typo_correction
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "nihoa1" --expect-commit "你好")
    set_tests_properties(typo_correction PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME letter_word
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "upan1" --expect-commit "U盘")
    set_tests_properties(letter_word PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME u_mode_strokes
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "uspnp1" --expect-commit "少")
    set_tests_properties(u_mode_strokes PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME v_mode_numbers
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "v123a" --expect-commit "一百二十三")
    set_tests_properties(v_mode_numbers PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME v_mode_formula
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "v1+2*3\\S" --expect-commit "7")
    set_tests_properties(v_mode_formula PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME symbol_menu_emoji
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "/bq1" --expect-commit "😀")
    set_tests_properties(symbol_menu_emoji PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME symbol_follow
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user"
                --keys "shang2" --expect-commit "↑")
    set_tests_properties(symbol_follow PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME fuzzy_pinyin
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user-fuzzy"
                --keys "zongguo1" --expect-commit "中国")
    set_tests_properties(fuzzy_pinyin PROPERTIES
        ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-config-fuzzy")
    add_test(NAME shuangpin_reading_gate_fhan
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user-sp"
                --keys "fhan" --expect "方案" --reject "反感")
    set_tests_properties(shuangpin_reading_gate_fhan PROPERTIES
        ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-config-shuangpin")
    add_test(NAME shuangpin_reading_gate_vuqi
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user-sp"
                --keys "vuqi" --expect "筑起" --reject "竹签")
    set_tests_properties(shuangpin_reading_gate_vuqi PROPERTIES
        ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-config-shuangpin")
    add_test(NAME shuangpin_completion_vuq
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user-sp"
                --keys "vuq" --expect "竹签")
    set_tests_properties(shuangpin_completion_vuq PROPERTIES
        ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-config-shuangpin")
    add_test(NAME shuangpin_mixed_initials
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user-sp"
                --keys "zgrm1" --expect-commit "中国人民")
    set_tests_properties(shuangpin_mixed_initials PROPERTIES
        ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-config-shuangpin")
    add_test(NAME shoudao_shuangpin
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user-sd"
                --keys "nihd\\S" --expect-commit "你好")
    set_tests_properties(shoudao_shuangpin PROPERTIES
        ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-config-shoudao")
    add_test(NAME auto_space
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user-space"
                --keys "\\Thello1\\Tnihao\\S" --expect-commit "hello 你好")
    set_tests_properties(auto_space PROPERTIES ENVIRONMENT "${ZHIYI_QUERY_ENV}")
    add_test(NAME auto_pair
        COMMAND zhiyi-query --data "${ZHIYI_GENERATED_DATA}"
                --user "${CMAKE_BINARY_DIR}/test-user-pair"
                --surround-before "" --surround-after ""
                --keys "(" --expect-commit "（）")
    set_tests_properties(auto_pair PROPERTIES
        ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/test-config-autopair")

    add_executable(zhiyi-feature-test tools/engine_features_test.cpp)
    target_link_libraries(zhiyi-feature-test PRIVATE zhiyi-core)
    target_include_directories(zhiyi-feature-test PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_compile_definitions(zhiyi-feature-test PRIVATE
        ZHIYI_TEST_DATA_DIR="${ZHIYI_GENERATED_DATA}")
    add_dependencies(zhiyi-feature-test zhiyi-dictionaries)
    add_test(NAME engine_features COMMAND zhiyi-feature-test)

    if(ZHIYI_ENABLE_FCITX5 AND TARGET Fcitx5::Module::TestFrontend)
        # End-to-end test of the real fcitx5 addon .so inside an in-process
        # fcitx5 Instance, driving keys through fcitx5's own testfrontend
        # addon and asserting commits / panel contents (same approach as
        # fcitx5-chinese-addons' testpinyin).
        file(MAKE_DIRECTORY
            "${CMAKE_BINARY_DIR}/test/fcitx5/addon"
            "${CMAKE_BINARY_DIR}/test/fcitx5/inputmethod")
        configure_file("${CMAKE_SOURCE_DIR}/data/fcitx5-addon-zhiyi.conf"
            "${CMAKE_BINARY_DIR}/test/fcitx5/addon/zhiyi.conf" COPYONLY)
        configure_file("${CMAKE_SOURCE_DIR}/data/fcitx5-im-zhiyi.conf"
            "${CMAKE_BINARY_DIR}/test/fcitx5/inputmethod/zhiyi.conf" COPYONLY)
        file(WRITE "${CMAKE_BINARY_DIR}/test/fcitx5/addon/testfrontend.conf"
            "[Addon]\nName=testfrontend\nType=SharedLibrary\n"
            "Library=libtestfrontend\nCategory=Frontend\n")
        # A pass-through "keyboard slot" entry backed by fcitx5's testim addon
        # (system libtestim.so): makes the group a real two-member list so
        # the core trigger keys can deactivate zhiyi.
        file(WRITE "${CMAKE_BINARY_DIR}/test/fcitx5/inputmethod/testkb.conf"
            "[InputMethod]\nName=TestKB\nIcon=fcitx\nLabel=T\nLangCode=en\n"
            "Addon=testim\n")
        add_executable(zhiyi-fcitx5-test tools/zhiyi_fcitx5_test.cpp)
        target_link_libraries(zhiyi-fcitx5-test PRIVATE
            Fcitx5::Core Fcitx5::Module::TestFrontend)
        if(Fcitx5Core_VERSION VERSION_GREATER_EQUAL 5.1.19)
            target_compile_features(zhiyi-fcitx5-test PRIVATE cxx_std_20)
        endif()
        target_include_directories(zhiyi-fcitx5-test PRIVATE
            "${CMAKE_SOURCE_DIR}/src")
        target_compile_definitions(zhiyi-fcitx5-test PRIVATE
            ZHIYI_TEST_DATA_DIR="${CMAKE_BINARY_DIR}/data"
            ZHIYI_TEST_BUILD_DIR="${CMAKE_BINARY_DIR}")
        add_dependencies(zhiyi-fcitx5-test zhiyi-dictionaries zhiyi-addon-fcitx5)
        add_test(NAME fcitx5_end_to_end COMMAND zhiyi-fcitx5-test)
    endif()
endif()

# ---- Installation ----
if(ZHIYI_ENABLE_FCITX4)
    install(TARGETS zhiyi-addon LIBRARY
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/fcitx")
    install(FILES "${CMAKE_SOURCE_DIR}/data/fcitx-zhiyi.conf"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx/addon")
    install(FILES "${CMAKE_SOURCE_DIR}/data/zhiyi.conf"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx/inputmethod")
endif()
if(ZHIYI_ENABLE_FCITX5)
    # FCITX_INSTALL_ADDONDIR is exported by Fcitx5Core's CMake package
    # (/usr/lib/<triplet>/fcitx5); the addon descriptor and the input method
    # registration follow fcitx5's pkgdata layout.
    install(TARGETS zhiyi-addon-fcitx5 LIBRARY
            DESTINATION "${FCITX_INSTALL_ADDONDIR}")
    install(FILES "${CMAKE_SOURCE_DIR}/data/fcitx5-addon-zhiyi.conf"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx5/addon"
            RENAME "zhiyi.conf")
    install(FILES "${CMAKE_SOURCE_DIR}/data/fcitx5-im-zhiyi.conf"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx5/inputmethod"
            RENAME "zhiyi.conf")
    install(FILES "${CMAKE_SOURCE_DIR}/data/icons/zhiyi-tray-cn.png"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/24x24/apps"
            RENAME "fcitx-zhiyi.png")
    # Classic-ui themes generated from the Qingjian skins by
    # scripts/generate_fcitx5_themes.py (committed, no Pillow needed).
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/fcitx5-themes/"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx5/themes")
endif()
install(FILES ${ZHIYI_DICT_FILES}
        DESTINATION "${CMAKE_INSTALL_DATADIR}/zhiyi/data")
install(DIRECTORY "${CMAKE_SOURCE_DIR}/vendor/schemas/"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/zhiyi/data/schemas"
        FILES_MATCHING PATTERN "*.json")
install(FILES "${CMAKE_SOURCE_DIR}/vendor/data/default.json"
              "${CMAKE_SOURCE_DIR}/vendor/data/punctuation.json"
              "${CMAKE_SOURCE_DIR}/vendor/data/themes.json"
              "${CMAKE_SOURCE_DIR}/vendor/data/english.words.tsv"
              "${CMAKE_SOURCE_DIR}/vendor/data/symbols.json"
              "${CMAKE_SOURCE_DIR}/vendor/data/uv_chars.tsv"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/zhiyi/data")
# Fcitx4 classic-ui skins ported from the Qingjian project (GPL-3.0-or-later):
# /usr/share/fcitx/skin/<id>/fcitx_skin.conf + PNGs, selectable in fcitx
# appearance settings. Generated by scripts/generate_skin.py, committed so the
# build does not need Pillow.
if(ZHIYI_ENABLE_FCITX4)
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/skins/"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx/skin")
endif()
install(PROGRAMS "${CMAKE_SOURCE_DIR}/scripts/zhiyi-config"
        DESTINATION "${CMAKE_INSTALL_BINDIR}")
# Tray settings daemon (AppIndicator): icon shows only while zhiyi is the
# active input method; the menu exposes every config key plus skin switching.
# Works with both fcitx4 and fcitx5 (auto-detected via dbus at startup).
install(PROGRAMS "${CMAKE_SOURCE_DIR}/scripts/zhiyi-tray"
        DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES "${CMAKE_SOURCE_DIR}/data/zhiyi-tray.desktop"
        DESTINATION "/etc/xdg/autostart")
install(FILES "${CMAKE_SOURCE_DIR}/data/icons/zhiyi-tray-cn.png"
              "${CMAKE_SOURCE_DIR}/data/icons/zhiyi-tray-en.png"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/zhiyi/icons")
install(FILES "${CMAKE_SOURCE_DIR}/README.md"
        DESTINATION "${CMAKE_INSTALL_DOCDIR}")
# GPL-3.0 project: ship the license, notices and the upstream dictionary
# licenses (rime-ice GPL-3.0, Apache-2.0, LGPL, ...) with the binary package.
install(FILES "${CMAKE_SOURCE_DIR}/vendor/licenses/LICENSE"
        DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME copyright)
install(FILES "${CMAKE_SOURCE_DIR}/vendor/licenses/NOTICE"
              "${CMAKE_SOURCE_DIR}/vendor/licenses/THIRD_PARTY_NOTICES.txt"
        DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(DIRECTORY "${CMAKE_SOURCE_DIR}/vendor/licenses/data/"
        DESTINATION "${CMAKE_INSTALL_DOCDIR}/licenses")

# ---- Debian package ----
# Packaging is done by scripts/build-deb.sh via `cmake --install` into a
# staging tree followed by `dpkg-deb -b -Zgzip -z1`. CPack's default xz
# compression takes a very long time on the ~46 MiB binary dictionaries, so
# it is intentionally not used here. packaging/control.in is expanded by that
# script after install, when Installed-Size and the framework dependencies
# (whatever front ends were built) are known.
