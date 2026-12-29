# Builds the command-line module into a static library.

include ../../common.mk

TARGET := $(BUILD_DIR)/cli/libcli.a

# cli.cpp needs the token constants, through table/init.hpp.
# common.mk knows how to build $(PARSER_H) from parser.y.
SRCS   := cli.cpp
OBJS   := $(SRCS:%.cpp=$(BUILD_DIR)/cli/%.o)
DEPS   := $(OBJS:.o=.d)

CPPFLAGS += -I$(PARSER_DIR)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	@printf "  AR      %s\n" "$@"
	@$(AR) rcs $@ $^

$(BUILD_DIR)/cli/%.o: %.cpp
	@mkdir -p $(dir $@)
	@printf "  CXX     %s\n" "$<"
	@$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(DEPFLAGS) -c -o $@ $<

$(BUILD_DIR)/cli/cli.o: $(PARSER_H)

clean:
	@rm -rf $(BUILD_DIR)/cli
	@printf "  CLEAN   %s\n" "$(BUILD_DIR)/cli"

-include $(DEPS)
