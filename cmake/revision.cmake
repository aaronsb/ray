# Read at build time, including branch changes and local tracked edits.
# A source archive must never inherit the revision of a parent checkout.
set(revision "unknown")
if(EXISTS "${SOURCE}/.git")
    execute_process(COMMAND git describe --always --abbrev=12 --dirty=-dirty --match ""
        WORKING_DIRECTORY "${SOURCE}" RESULT_VARIABLE status OUTPUT_VARIABLE head
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(status EQUAL 0 AND head MATCHES "^[0-9a-f]+(-dirty)?$")
        set(revision "${head}")
    endif()
endif()
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT "#define RAY_REVISION \"@revision@\"\n" @ONLY)
