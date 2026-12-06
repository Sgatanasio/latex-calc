# Builds the solver module into a static library.

include ../../common.mk

TARGET := $(BUILD_DIR)/solver/libsolver.a

SRCS   := solver.cpp
OBJS   := $(SRCS:%.cpp=$(BUILD_DIR)/solver/%.o)
DEPS   := $(OBJS:.o=.d)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	@printf "  AR      %s\n" "$@"
	@$(AR) rcs $@ $^

$(BUILD_DIR)/solver/%.o: %.cpp
	@mkdir -p $(dir $@)
	@printf "  CXX     %s\n" "$<"
	@$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(DEPFLAGS) -c -o $@ $<

clean:
	@rm -rf $(BUILD_DIR)/solver
	@printf "  CLEAN   %s\n" "$(BUILD_DIR)/solver"

-include $(DEPS)
