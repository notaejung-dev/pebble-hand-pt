# 자이로 펌웨어용 SDK(notaejung-dev/PebbleOS taejung/v4.48.3-gyro)로 빌드할 때 쓰는 설정
# 공식 SDK 빌드(pebble build, wscript)는 이 파일을 쓰지 않으며, 그때는 에어 마우스 메뉴가 숨겨짐
cmake_minimum_required(VERSION 3.20)

# project() 앞에서 SDK가 툴체인을 고른다
find_package(PebbleSDK REQUIRED HINTS $ENV{PEBBLE_SDK})

project(pebble-hand-pt C)

pebble_app(SOURCES src/c/main.c src/c/gesture.c src/c/airmouse.c)

# 자이로 API가 있는 SDK라는 표시: 에어 마우스 메뉴와 자이로 코드를 켬
target_compile_definitions(app INTERFACE HANDPT_GYRO=1)
