# AbpMcp2221.dll - core library

add_library(AbpMcp2221 SHARED
    include/abp_mcp2221.h
    include/abp_mcp2221.hpp
    src/abp_mcp2221.cpp
    src/abp_sensor.h
    src/mcp2221_hid.h
    src/mcp2221_hid.cpp
)

target_include_directories(AbpMcp2221
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        src
)

target_compile_definitions(AbpMcp2221
    PRIVATE
        ABPMCP_BUILD_DLL
        ABPMCP_VERSION_STRING="${PROJECT_VERSION}"
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
)

target_link_libraries(AbpMcp2221 PRIVATE hid setupapi)

# Installable package: include/, lib/AbpMcp2221.lib, bin/AbpMcp2221.dll
install(TARGETS AbpMcp2221
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib)
install(FILES include/abp_mcp2221.h include/abp_mcp2221.hpp DESTINATION include)
