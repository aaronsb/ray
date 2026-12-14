execute_process(COMMAND "${CHECK}" "${SCENE}" --json OUTPUT_FILE "${CONFIG}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${NODE}" "${CMAKE_CURRENT_LIST_DIR}/dispenser.mjs" "${CONFIG}" "${SCENE}"
                COMMAND_ERROR_IS_FATAL ANY)
