cmake_minimum_required(VERSION 3.16)

project(modbus_tb_libmodbus_paho LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# include path ของ MSYS2 MinGW64 (มีทั้ง libmodbus และ paho.mqtt.c)
include_directories(
    "C:/msys64/mingw64/include"
)

add_executable(main main.cpp)

# ลิงก์ libmodbus + Paho MQTT C + Winsock2
target_link_libraries(main
    PRIVATE
        modbus          # จาก libmodbus (mingw-w64-x86_64-libmodbus-git) [web:138][web:137]
        paho-mqtt3c     # จาก paho.mqtt.c (non-SSL client) [web:99][web:123]
        ws2_32          # Winsock2 บน Windows สำหรับ TCP sockets [web:125][web:126]
)
