# oscore: pure C++17 algorithms (no Qt, no threads)
add_library(oscore STATIC scheduler.cpp memory.cpp deadlock.cpp io_formats.cpp integrated.cpp sync.cpp disk.cpp procmgmt.cpp iomodel.cpp memadv.cpp ipc.cpp threads.cpp vfs.cpp heap.cpp heapanim.cpp sysmon.cpp jobctl.cpp rtsched.cpp mlq.cpp workspace.cpp syslab.cpp syslab_samples.cpp fsanim.cpp ioanim.cpp ipcanim.cpp)
target_include_directories(oscore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
