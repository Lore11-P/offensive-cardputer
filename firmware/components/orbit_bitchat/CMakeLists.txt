idf_component_register(
  SRCS "src/BitchatProtocol.cpp" "src/BitchatBle.cpp" "src/BitchatUi.cpp"
       "third_party/tweetnacl.c" "third_party/puff.c"
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS "src" "third_party"
  REQUIRES bt mbedtls orbit_ui orbit_hal orbit_settings nvs_flash esp_timer
)
