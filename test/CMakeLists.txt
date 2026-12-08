# AbpTest.exe - console test program

add_executable(AbpTest main.cpp)

target_link_libraries(AbpTest PRIVATE AbpMcp2221)
target_compile_definitions(AbpTest PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)

# Visual Studio: make AbpTest the startup project
set_property(DIRECTORY ${PROJECT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT AbpTest)

install(TARGETS AbpTest RUNTIME DESTINATION bin)
