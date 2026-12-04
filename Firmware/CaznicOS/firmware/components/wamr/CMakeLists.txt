# WAMR 2.4.6 for code blocks (proposal §1.4, M23). Placeholder of the M23 scaffold: the work package "WAMR and the VM"
# fills it (ESP-IDF component, host and Emscripten library caznic_wamr). Until then no build has a code VM.
if(ESP_PLATFORM)
  idf_component_register()
endif()
