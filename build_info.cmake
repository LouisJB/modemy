# Run at build time so the reported commit follows HEAD without reconfiguring.
execute_process(
    COMMAND git -C "${SOURCE_DIR}" rev-parse --short HEAD
    OUTPUT_VARIABLE commit
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE result
)
if(NOT result EQUAL 0)
    set(commit "unknown")
endif()
file(WRITE "${OUTPUT}.tmp"
    "#pragma once\n\nnamespace rtty {\n\ninline constexpr char kBuildCommit[] = \"${commit}\";\n\n}\n")
configure_file("${OUTPUT}.tmp" "${OUTPUT}" COPYONLY)
