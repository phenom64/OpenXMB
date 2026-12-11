add_library(openxmb_desktop_core STATIC
  "${PROJECT_SOURCE_DIR}/src/desktop/library.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/session.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/runners.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/discs.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/memory_cards.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/media_discs.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/steam.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/http.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/rpcs3_trophies.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/trophy_watch.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/trophy_sound.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/rpcs3_session.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/retroachievements.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/youtube.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/libretro_cores.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/steamgriddb.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/preview_audio.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/discord_presence.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/friends.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/signature.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/passcode.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/updater.cpp"
  "${PROJECT_SOURCE_DIR}/src/desktop/remote_play.cpp")
add_library(OpenXMB::DesktopCore ALIAS openxmb_desktop_core)
target_compile_features(openxmb_desktop_core PUBLIC cxx_std_23)
target_include_directories(openxmb_desktop_core PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_include_directories(openxmb_desktop_core PRIVATE ${OPENXMB_FFMPEG_INCLUDE_DIRS})
target_link_directories(openxmb_desktop_core PUBLIC ${OPENXMB_FFMPEG_LIBRARY_DIRS})
target_link_libraries(openxmb_desktop_core PUBLIC nlohmann_json::nlohmann_json SDL2::SDL2 SDL2_mixer::SDL2_mixer ${OPENXMB_FFMPEG_LIBRARIES})
target_link_libraries(openxmb_desktop_core PRIVATE pugixml::pugixml ZLIB::ZLIB)
find_package(LibArchive REQUIRED)
target_link_libraries(openxmb_desktop_core PRIVATE LibArchive::LibArchive)
target_compile_definitions(openxmb_desktop_core PRIVATE OPENXMB_HAVE_LIBARCHIVE=1)
find_package(zstd CONFIG QUIET)
if(TARGET zstd::libzstd_shared)
  target_link_libraries(openxmb_desktop_core PRIVATE zstd::libzstd_shared)
  target_compile_definitions(openxmb_desktop_core PRIVATE OPENXMB_HAVE_ZSTD=1)
elseif(TARGET zstd::libzstd_static)
  target_link_libraries(openxmb_desktop_core PRIVATE zstd::libzstd_static)
  target_compile_definitions(openxmb_desktop_core PRIVATE OPENXMB_HAVE_ZSTD=1)
else()
  find_path(OPENXMB_ZSTD_INCLUDE_DIR NAMES zstd.h)
  find_library(OPENXMB_ZSTD_LIBRARY NAMES zstd libzstd)
  if(OPENXMB_ZSTD_INCLUDE_DIR AND OPENXMB_ZSTD_LIBRARY)
    target_include_directories(openxmb_desktop_core PRIVATE "${OPENXMB_ZSTD_INCLUDE_DIR}")
    target_link_libraries(openxmb_desktop_core PRIVATE "${OPENXMB_ZSTD_LIBRARY}")
    target_compile_definitions(openxmb_desktop_core PRIVATE OPENXMB_HAVE_ZSTD=1)
  endif()
endif()
if(WIN32)
  target_link_libraries(openxmb_desktop_core PRIVATE bcrypt version)
endif()
set_target_properties(openxmb_desktop_core PROPERTIES CXX_SCAN_FOR_MODULES OFF)
find_package(Threads REQUIRED)
target_link_libraries(openxmb_desktop_core PRIVATE Threads::Threads)
target_link_libraries(openxmb_desktop_core PUBLIC OpenXMB::Integrations)
find_package(CURL QUIET)
if(CURL_FOUND)
  target_compile_definitions(openxmb_desktop_core PRIVATE OPENXMB_HAVE_CURL=1)
  target_link_libraries(openxmb_desktop_core PRIVATE CURL::libcurl)
endif()
if(OPENXMB_BUILD_NATIVE_TESTS)
  foreach(_feature IN ITEMS discs memory_cards media_discs steam http rpcs3_trophy trophy_watch trophy_sound rpcs3_session retroachievements async_job youtube libretro_cores steamgriddb discord_presence friends signature passcode updater remote_play)
    add_executable(openxmb_${_feature}_tests "${PROJECT_SOURCE_DIR}/tests/desktop/${_feature}_tests.cpp")
    target_link_libraries(openxmb_${_feature}_tests PRIVATE OpenXMB::DesktopCore)
    set_target_properties(openxmb_${_feature}_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    add_test(NAME openxmb_${_feature}_tests COMMAND openxmb_${_feature}_tests)
  endforeach()
  set_tests_properties(openxmb_async_job_tests PROPERTIES TIMEOUT 10)
  set_tests_properties(openxmb_discord_presence_tests PROPERTIES TIMEOUT 30)
  set_tests_properties(openxmb_trophy_sound_tests PROPERTIES TIMEOUT 20 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
  target_link_libraries(openxmb_youtube_tests PRIVATE LibArchive::LibArchive)
  target_link_libraries(openxmb_libretro_cores_tests PRIVATE LibArchive::LibArchive)
  if(WIN32)
    target_link_libraries(openxmb_youtube_tests PRIVATE bcrypt)
  endif()
  add_executable(openxmb_runner_tests "${PROJECT_SOURCE_DIR}/tests/desktop/runner_tests.cpp")
  target_link_libraries(openxmb_runner_tests PRIVATE OpenXMB::DesktopCore)
  set_target_properties(openxmb_runner_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_runner_tests COMMAND openxmb_runner_tests)
  add_executable(openxmb_session_child "${PROJECT_SOURCE_DIR}/tests/desktop/session_child.cpp")
  target_compile_features(openxmb_session_child PRIVATE cxx_std_23)
  target_link_libraries(openxmb_session_child PRIVATE nlohmann_json::nlohmann_json)
  set_target_properties(openxmb_session_child PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_executable(openxmb_session_tests "${PROJECT_SOURCE_DIR}/tests/desktop/session_tests.cpp")
  target_link_libraries(openxmb_session_tests PRIVATE OpenXMB::DesktopCore OpenXMB::Integrations)
  set_target_properties(openxmb_session_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_session_tests COMMAND openxmb_session_tests "$<TARGET_FILE:openxmb_session_child>")
  set_tests_properties(openxmb_session_tests PROPERTIES TIMEOUT 30)
  add_executable(openxmb_desktop_library_tests "${PROJECT_SOURCE_DIR}/tests/desktop/library_tests.cpp")
  target_link_libraries(openxmb_desktop_library_tests PRIVATE OpenXMB::DesktopCore)
  set_target_properties(openxmb_desktop_library_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_desktop_library_tests COMMAND openxmb_desktop_library_tests)
  add_executable(openxmb_rpcs3_library_tests "${PROJECT_SOURCE_DIR}/tests/desktop/rpcs3_library_tests.cpp")
  target_link_libraries(openxmb_rpcs3_library_tests PRIVATE OpenXMB::DesktopCore)
  set_target_properties(openxmb_rpcs3_library_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_rpcs3_library_tests COMMAND openxmb_rpcs3_library_tests)
  set_tests_properties(openxmb_rpcs3_library_tests PROPERTIES TIMEOUT 20)

  add_executable(openxmb_game_preview_audio_tests "${PROJECT_SOURCE_DIR}/tests/desktop/preview_audio_tests.cpp")
  target_link_libraries(openxmb_game_preview_audio_tests PRIVATE OpenXMB::DesktopCore)
  set_target_properties(openxmb_game_preview_audio_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_game_preview_audio_tests COMMAND openxmb_game_preview_audio_tests)
  set_tests_properties(openxmb_game_preview_audio_tests PROPERTIES ENVIRONMENT "SDL_AUDIODRIVER=dummy" TIMEOUT 10)
  set_tests_properties(openxmb_desktop_library_tests PROPERTIES TIMEOUT 20)
endif()
