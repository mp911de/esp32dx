add_library(network STATIC ../components/network/bridge/guest-port.c ../components/network/bridge/bridge.c
  network/peer.c network/pcap.c network/tcp.c network/forward.c)
target_include_directories(network PUBLIC ../components/network/include network)
target_compile_options(network PRIVATE -Wall -Wextra -Werror -pedantic)
add_executable(check-guestnet network/native-test.c)
target_link_libraries(check-guestnet PRIVATE network)
target_compile_options(check-guestnet PRIVATE -Wall -Wextra -Werror -pedantic)
target_compile_options(check-guestnet PRIVATE -UNDEBUG)

native_executable(check-machine-network net-machine-test.c tiny386_fast)
target_compile_options(check-machine-network PRIVATE -UNDEBUG)

find_package(Threads REQUIRED)
add_executable(check-ethernet ethernet-test.c)
target_link_libraries(check-ethernet PRIVATE network Threads::Threads)
target_compile_options(check-ethernet PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
