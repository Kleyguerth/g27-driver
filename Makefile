CXX64 := /ucrt64/bin/g++
CXX32 := /mingw32/bin/g++

CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -Iinclude
LDFLAGS_STATIC := -static -static-libgcc -static-libstdc++
HID_LIBS := -lhid -lsetupapi
COM_LIBS := -lole32 -luuid

BUILD_DIR := build

.PHONY: all test clean

all: \
	$(BUILD_DIR)/g27_ctl.exe \
	$(BUILD_DIR)/g27_tray.exe \
	$(BUILD_DIR)/g27_ffb_x64.dll \
	$(BUILD_DIR)/g27_ffb_x86.dll \
	$(BUILD_DIR)/g27_ffb_test_x64.exe \
	$(BUILD_DIR)/g27_ffb_test_x86.exe

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/g27_ctl.exe: src/cli/g27_ctl.cpp src/cli/registry_setup.cpp src/hid_device.cpp include/g27_protocol.hpp include/hid_device.hpp include/registry_setup.hpp include/dinput_ffb_driver.hpp | $(BUILD_DIR)
	$(CXX64) $(CXXFLAGS) src/cli/g27_ctl.cpp src/cli/registry_setup.cpp src/hid_device.cpp -o $@ $(LDFLAGS_STATIC) $(HID_LIBS) -ladvapi32

$(BUILD_DIR)/g27_tray.exe: src/tray/g27_tray.cpp src/hid_device.cpp include/g27_protocol.hpp include/hid_device.hpp | $(BUILD_DIR)
	$(CXX64) $(CXXFLAGS) -mwindows src/tray/g27_tray.cpp src/hid_device.cpp -o $@ $(LDFLAGS_STATIC) $(HID_LIBS) -ladvapi32 -lshell32 -luser32

$(BUILD_DIR)/g27_ffb_x64.dll: src/ffb_dll/g27_ffb_dll.cpp src/ffb_dll/g27_ffb.def src/hid_device.cpp include/dinput_ffb_driver.hpp include/g27_protocol.hpp include/hid_device.hpp | $(BUILD_DIR)
	$(CXX64) $(CXXFLAGS) -shared src/ffb_dll/g27_ffb_dll.cpp src/hid_device.cpp src/ffb_dll/g27_ffb.def -o $@ $(LDFLAGS_STATIC) $(HID_LIBS) $(COM_LIBS)

$(BUILD_DIR)/g27_ffb_x86.dll: src/ffb_dll/g27_ffb_dll.cpp src/ffb_dll/g27_ffb.def src/hid_device.cpp include/dinput_ffb_driver.hpp include/g27_protocol.hpp include/hid_device.hpp | $(BUILD_DIR)
	PATH="/mingw32/bin:$$PATH" $(CXX32) $(CXXFLAGS) -shared src/ffb_dll/g27_ffb_dll.cpp src/hid_device.cpp src/ffb_dll/g27_ffb.def -o $@ $(LDFLAGS_STATIC) -Wl,--kill-at,--enable-stdcall-fixup $(HID_LIBS) $(COM_LIBS)

$(BUILD_DIR)/g27_ffb_test_x64.exe: src/test/g27_ffb_test.cpp include/dinput_ffb_driver.hpp include/g27_protocol.hpp | $(BUILD_DIR)
	$(CXX64) $(CXXFLAGS) src/test/g27_ffb_test.cpp -o $@ $(LDFLAGS_STATIC) $(COM_LIBS)

$(BUILD_DIR)/g27_ffb_test_x86.exe: src/test/g27_ffb_test.cpp include/dinput_ffb_driver.hpp include/g27_protocol.hpp | $(BUILD_DIR)
	PATH="/mingw32/bin:$$PATH" $(CXX32) $(CXXFLAGS) src/test/g27_ffb_test.cpp -o $@ $(LDFLAGS_STATIC) $(COM_LIBS)

test: $(BUILD_DIR)/g27_ffb_test_x64.exe $(BUILD_DIR)/g27_ffb_test_x86.exe $(BUILD_DIR)/g27_ffb_x64.dll $(BUILD_DIR)/g27_ffb_x86.dll
	./$(BUILD_DIR)/g27_ffb_test_x64.exe
	./$(BUILD_DIR)/g27_ffb_test_x86.exe

clean:
	rm -rf $(BUILD_DIR)
