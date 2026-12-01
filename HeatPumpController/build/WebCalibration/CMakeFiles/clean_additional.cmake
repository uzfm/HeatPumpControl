# Additional clean files
cmake_minimum_required(VERSION 3.16)

if("${CONFIG}" STREQUAL "" OR "${CONFIG}" STREQUAL "Debug")
  file(REMOVE_RECURSE
  "E:\\PROGRAM\\HeatPumpControl\\HeatPumpController\\build\\Debug\\HeatPumpController.map"
  "HeatPumpController.hex"
  )
endif()
