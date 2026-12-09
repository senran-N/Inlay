cmake_minimum_required(VERSION 3.24)
# A real SDL device, not the requested name, determines the JSON renderer field.
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "SDL_GPU_DRIVER=inlay-invalid-backend"
 "ETCH_GPU_DRIVER=inlay-invalid-backend" "${CLI}" test "${FIXTURE}" --json --renderer "${REQUEST}"
 RESULT_VARIABLE code OUTPUT_VARIABLE report ERROR_VARIABLE log TIMEOUT 45)
if(NOT code EQUAL 0)
 message(FATAL_ERROR "Explicit --renderer ${REQUEST} did not run: ${report}\n${log}")
endif()
string(JSON actual GET "${report}" renderer)
string(JSON passed GET "${report}" ok)
if(NOT passed OR NOT actual STREQUAL EXPECTED)
 message(FATAL_ERROR "Expected device ${EXPECTED}, got ${report}")
endif()
