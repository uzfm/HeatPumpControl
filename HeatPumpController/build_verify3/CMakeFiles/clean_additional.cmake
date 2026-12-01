# Additional clean files
cmake_minimum_required(VERSION 3.16)

if("${CONFIG}" STREQUAL "" OR "${CONFIG}" STREQUAL "Release")
  file(REMOVE_RECURSE
  "E:\\PROGRAM\\HeatPumpControl\\HeatPumpController\\build\\Release\\HeatPumpController.map"
  "HeatPumpController.hex"
  )
endif()
