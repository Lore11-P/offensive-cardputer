idf_component_register(
  SRCS "src/BitchatProtocol.cpp" "src/BitchatBle.cpp" "src/BitchatUi.cpp"
       "src/BitchatImage.cpp" "src/JpegToRgb332.cpp"
       "third_party/tweetnacl.c" "third_party/puff.c" "third_party/JPEGDEC.cpp"
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS "src" "third_party"
  REQUIRES bt mbedtls orbit_ui orbit_hal orbit_settings orbit_store nvs_flash esp_timer
)
