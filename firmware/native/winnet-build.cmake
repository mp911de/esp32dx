add_custom_target(winnet-image
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/baseline.py"
    "${CMAKE_BINARY_DIR}" --through network
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/baseline.py"
    "${CMAKE_BINARY_DIR}" --media-component tcpip --directory TCPIP
    --base-image "${CMAKE_BINARY_DIR}/windows/wfw311.img" --output "${CMAKE_BINARY_DIR}/winnet/unconfigured.img"
  DEPENDS windows-image esp386dx-native native-media diskview-tool VERBATIM)
