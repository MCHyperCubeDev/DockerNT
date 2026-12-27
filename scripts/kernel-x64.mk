# Native Linux AMD64 development build, independent of Android NDK.
CXX ?= g++
OPT ?= -O1
DEBUG ?= -g1
CXXFLAGS += -std=c++20 $(OPT) $(DEBUG) -fPIE -fno-rtti -pthread -I kernel/src -MMD -MP
LDFLAGS += -static-pie -pthread -Wl,-z,noexecstack
ROOT := kernel/src
OUT := build/kernel-x64
CPP := $(filter-out $(ROOT)/trap.cpp $(ROOT)/debug.cpp $(ROOT)/oldcpu.cpp,$(wildcard $(ROOT)/*.cpp $(ROOT)/nt/*.cpp $(ROOT)/win32k/*.cpp)) $(ROOT)/arch/x64/trap.cpp $(ROOT)/arch/x64/debug.cpp $(ROOT)/arch/x64/oldcpu.cpp
OBJ := $(patsubst $(ROOT)/%.cpp,$(OUT)/%.o,$(CPP)) $(OUT)/arch/x64/enter.o
.PHONY: all
all: $(OUT)/pocketnt
$(OUT)/pocketnt: $(OBJ)
	$(CXX) $(LDFLAGS) $^ -o $@
$(OUT)/%.o: $(ROOT)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(OUT)/arch/x64/enter.o: $(ROOT)/arch/x64/enter.S
	@mkdir -p $(dir $@)
	$(CXX) -fPIE -c $< -o $@
-include $(OBJ:.o=.d)
