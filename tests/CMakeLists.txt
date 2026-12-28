if(BUILD_AUDIO)
  add_executable(holonight_system_audio_tests
    main.cpp
    test_audio_controller.cpp
    test_audio_device_model.cpp
    test_audio_stream_model.cpp
    test_pulse_audio_backend.cpp
  )
  target_include_directories(holonight_system_audio_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/audio)
  target_link_libraries(holonight_system_audio_tests PRIVATE
    HoloNightSystem::Audio Qt6::Test GTest::gtest GTest::gmock PkgConfig::LIBPULSE
  )
  add_test(NAME holonight_system_audio_tests COMMAND holonight_system_audio_tests)

  add_test(NAME holonight_system_audio_install_consumer
    COMMAND ${CMAKE_COMMAND}
      -DPROVIDER_SOURCE_DIR=${PROJECT_SOURCE_DIR}
      -DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/install-consumer
      -DCMAKE_GENERATOR=${CMAKE_GENERATOR}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_install_consumer.cmake
  )

endif()

if(BUILD_STORAGE)
  add_executable(holonight_system_storage_tests main.cpp test_storage_controller.cpp test_udisks2_backend.cpp)
  target_include_directories(holonight_system_storage_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/storage)
  target_link_libraries(holonight_system_storage_tests PRIVATE HoloNightSystem::Storage Qt6::DBus Qt6::Test GTest::gtest GTest::gmock)
  find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
  add_test(NAME holonight_system_storage_tests COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:holonight_system_storage_tests>)
  add_test(NAME holonight_system_storage_install_consumer
    COMMAND ${CMAKE_COMMAND} -DPROVIDER_SOURCE_DIR=${PROJECT_SOURCE_DIR}
      -DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/storage-install-consumer
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_storage_consumer.cmake)
endif()

if(BUILD_COMPOSITOR)
  target_compile_definitions(holonight_system_compositor PRIVATE HOLONIGHT_TESTS)
  add_executable(holonight_system_compositor_tests main.cpp test_keyboard_shortcuts.cpp test_hyprland_ipc.cpp
    test_hyprland_ipc_client.cpp test_hyprland_backend.cpp test_sway_ipc.cpp
    test_sway_backend.cpp test_sway_input_observer.cpp test_window_activation.cpp test_compositor_inventory.cpp)
  if(BUILD_COMPOSITOR_WAYLAND)
    target_sources(holonight_system_compositor_tests PRIVATE test_generic_workspace.cpp test_foreign_toplevel.cpp)
  endif()
  target_include_directories(holonight_system_compositor_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/compositor)
  target_compile_definitions(holonight_system_compositor_tests PRIVATE HOLONIGHT_TESTS)
  target_link_libraries(holonight_system_compositor_tests PRIVATE HoloNightSystem::Compositor Qt6::Network Qt6::Test GTest::gtest GTest::gmock)
  add_test(NAME holonight_system_compositor_tests COMMAND holonight_system_compositor_tests)
endif()

if(BUILD_COMPOSITOR AND BUILD_COMPOSITOR_WAYLAND)
  add_executable(keyboard_layout_smoke keyboard_layout_smoke.cpp)
  target_link_libraries(keyboard_layout_smoke PRIVATE HoloNightSystem::Compositor Qt6::Gui Qt6::Test)
  add_executable(output_layout_smoke output_layout_smoke.cpp)
  target_include_directories(output_layout_smoke SYSTEM PRIVATE ${PROJECT_BINARY_DIR}/src/compositor)
  target_link_libraries(output_layout_smoke PRIVATE HoloNightSystem::Compositor Qt6::Gui Qt6::Test Qt6::WaylandClient)
  add_executable(labwc_protocol_smoke labwc_protocol_smoke.cpp)
  target_include_directories(labwc_protocol_smoke PRIVATE ${PROJECT_SOURCE_DIR}/src/compositor)
  target_include_directories(labwc_protocol_smoke SYSTEM PRIVATE ${PROJECT_BINARY_DIR}/src/compositor)
  target_link_libraries(labwc_protocol_smoke PRIVATE HoloNightSystem::Compositor Qt6::Gui Qt6::WaylandClient)
endif()

if(BUILD_COMPOSITOR)
  add_test(NAME holonight_system_compositor_install_consumer
    COMMAND ${CMAKE_COMMAND} -DPROVIDER_SOURCE_DIR=${PROJECT_SOURCE_DIR}
      -DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/compositor-install-consumer
      -DCOMPOSITOR_WAYLAND=${BUILD_COMPOSITOR_WAYLAND}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_compositor_consumer.cmake)
endif()

if(BUILD_BLUETOOTH)
  add_executable(bluetooth_agent_client bluetooth_agent_client.cpp)
  target_include_directories(bluetooth_agent_client PRIVATE ${PROJECT_SOURCE_DIR}/src/bluetooth)
  target_link_libraries(bluetooth_agent_client PRIVATE HoloNightSystem::Bluetooth Qt6::DBus)
  add_executable(holonight_system_bluetooth_tests main.cpp test_bluetooth_controller.cpp test_bluez_backend.cpp)
  add_dependencies(holonight_system_bluetooth_tests bluetooth_agent_client)
  target_include_directories(holonight_system_bluetooth_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/bluetooth)
  target_link_libraries(holonight_system_bluetooth_tests PRIVATE HoloNightSystem::Bluetooth Qt6::DBus Qt6::Test GTest::gtest GTest::gmock)
  find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
  add_test(NAME holonight_system_bluetooth_tests COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:holonight_system_bluetooth_tests>)
  add_test(NAME holonight_system_bluetooth_install_consumer COMMAND ${CMAKE_COMMAND}
    -DPROVIDER_SOURCE_DIR=${PROJECT_SOURCE_DIR} -DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/bluetooth-install-consumer
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_bluetooth_consumer.cmake)
endif()
