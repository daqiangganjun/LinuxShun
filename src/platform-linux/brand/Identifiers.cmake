set(prefix "${BUILD}/identifiers-prefix")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=DESTDIR "${CMAKE_COMMAND}" --install "${BUILD}" --prefix "${prefix}" --strip
    OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND python3 "${BRAND}/identifiers.py" check "${prefix}" COMMAND_ERROR_IS_FATAL ANY)
