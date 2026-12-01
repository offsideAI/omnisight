# The title: Xbox Series X|S with the GDK, or a Windows development build.
set(sources main.cpp win_input.cpp win_narrator.cpp)
if(OMNISIGHT_XBOX)
  list(APPEND sources xbox_services.cpp "${CMAKE_SOURCE_DIR}/src/platform/common/http_curl.cpp")
else()
  list(APPEND sources http_winhttp.cpp)
endif()

add_executable(omnisight WIN32 ${sources})
target_include_directories(omnisight PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(omnisight PRIVATE omnisight_core omnisight_d3d12)

if(OMNISIGHT_XBOX)
  # xgameruntime: XGameRuntime, XSystem, XGameUI, XPersistentLocalStorage, XSpeechSynthesizer, XAccessibility.
  target_link_libraries(omnisight PRIVATE xgameruntime.lib XCurl.lib gameinput.lib xaudio2_9.lib)
else()
  target_link_libraries(omnisight PRIVATE winhttp xinput9_1_0 ole32 sapi shell32 user32)
  if(MINGW)
    # A self-contained executable: no MinGW runtime DLLs to ship beside it.
    target_link_options(omnisight PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
endif()

# Packaged assets travel beside the executable.
add_custom_command(TARGET omnisight POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:omnisight>/assets"
  COMMENT "Copying assets")
