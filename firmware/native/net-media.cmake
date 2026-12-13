foreach(dependency net_crynwr net_mtcp)
  esp386_dependency(${dependency})
endforeach()
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/network/driver.img"
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/net-media.py"
    "${CMAKE_BINARY_DIR}/freedos.img" "${net_crynwr_SOURCE_DIR}" "${net_mtcp_SOURCE_DIR}"
    "${CMAKE_BINARY_DIR}/network/driver.img"
  DEPENDS net-media.py net-fat.py "${CMAKE_BINARY_DIR}/freedos.img"
    "${net_crynwr_SOURCE_DIR}/DRIVERS/CRYNWR/NE2000.COM" "${net_mtcp_SOURCE_DIR}/NET/mTCP/ping.exe"
  VERBATIM)
add_custom_target(net-media DEPENDS "${CMAKE_BINARY_DIR}/network/driver.img")
