# Compare entire deterministic RGBA outputs, not just selected pixels.
foreach(dz 0 1)
    if(dz)
        set(mode --receiver-dz)
    else()
        set(mode --legacy-dz)
    endif()
    foreach(direct 0 1)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env
            EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1
            RG64_RECEIVER_DZ=${dz} RG64_DECAL_DIRECT=${direct} RG64_DECAL_REGION=0
            "${TEST}" "${mode}" "${OUT}/decal-${dz}-${direct}.rgba"
            RESULT_VARIABLE result)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "decal fixture failed: DZ=${dz} direct=${direct}: ${result}")
        endif()
    endforeach()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 RG64_RECEIVER_DZ=${dz}
        RG64_DECAL_DIRECT=0 RG64_DECAL_REGION=1
        "${TEST}" "${mode}" "${OUT}/decal-${dz}-region.rgba" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "regional decal fixture failed: ${result}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
        "${OUT}/decal-${dz}-0.rgba" "${OUT}/decal-${dz}-region.rgba" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "regional decal changed full RGBA with DZ=${dz}")
    endif()
    file(REMOVE "${OUT}/decal-${dz}-region.rgba")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
        "${OUT}/decal-${dz}-0.rgba" "${OUT}/decal-${dz}-1.rgba"
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "direct decal changed RGBA with DZ=${dz}")
    endif()
    file(SHA256 "${OUT}/decal-${dz}-0.rgba" digest)
    message(STATUS "DZ=${dz}: full RGBA equality, sha256=${digest}")
    file(REMOVE "${OUT}/decal-${dz}-0.rgba" "${OUT}/decal-${dz}-1.rgba")
endforeach()
