all: wordpro64.z64
.PHONY: all

BUILD_DIR = build
include $(N64_INST)/include/n64.mk

OBJS = $(BUILD_DIR)/main.o

wordpro64.z64: N64_ROM_TITLE = "WordPro 64"
wordpro64.z64: N64_ROM_SAVETYPE = eeprom16k

$(BUILD_DIR)/wordpro64.elf: $(OBJS)

clean:
	rm -rf $(BUILD_DIR) *.z64
.PHONY: clean

-include $(wildcard $(BUILD_DIR)/*.d)
