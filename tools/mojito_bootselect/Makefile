# mojito early startup picker (freestanding, EL1/MMU-off).
# Constants are passed by tools/mojito_boot_combined.py:
#   MOJITO_SEL_KREL   selector offset inside the kernel image
#   MOJITO_STEXT      original Android text entry
#   MOJITO_SHIM_KREL  combined BootShim offset
#   MOJITO_SPAN       stock kernel image_size (request page offset)
CC ?= clang
LD ?= ld.lld
OBJCOPY ?= llvm-objcopy

SUN ?= ../../sources/uefi_ref/Project-SunUEFI
MDE = $(SUN)/upstream/Mu-Silicium/Mu_Basecore/MdePkg/Include
SPLASH = $(SUN)/uefi/components/product-support/Library/ProductBootManagerLib
OUT ?= out

DEFS = -DMOJITO_SEL_KREL=$(MOJITO_SEL_KREL) -DMOJITO_STEXT=$(MOJITO_STEXT) \
       -DMOJITO_SHIM_KREL=$(MOJITO_SHIM_KREL) -DMOJITO_SPAN=$(MOJITO_SPAN)
ifeq ($(MOJITO_UEFI_ONLY),1)
DEFS += -DMOJITO_UEFI_ONLY
endif
FLAGS = --target=aarch64-linux-gnu -O2 -std=c11 -ffreestanding -fno-builtin \
  -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables \
  -fno-zero-initialized-in-bss -mgeneral-regs-only -mstrict-align -fshort-wchar \
  -Wall -Wextra -Werror -Wno-misleading-indentation \
  -DPIANO_EARLY_SPLASH -DPIANO_EARLY_CHOOSER \
  -I$(MDE) -I$(MDE)/AArch64 -I$(SPLASH) $(DEFS)

OBJS = $(OUT)/Entry.o $(OUT)/MojitoSelect.o $(OUT)/BootSelect.o \
       $(OUT)/BootRequest.o $(OUT)/EarlySplash.o $(OUT)/EarlyKeys.o \
       $(OUT)/EarlyMmio.o $(OUT)/ProductSplash.o

all: $(OUT)/selector.bin

$(OUT):
	mkdir -p "$@"
$(OUT)/Entry.o: Entry.S | $(OUT)
	$(CC) --target=aarch64-linux-gnu -c $< -o $@ $(DEFS)
$(OUT)/MojitoSelect.o: MojitoSelect.c | $(OUT)
	$(CC) $(FLAGS) -c $< -o $@
$(OUT)/BootSelect.o: BootSelect.c BootSelect.h | $(OUT)
	$(CC) $(FLAGS) -c $< -o $@
$(OUT)/BootRequest.o: BootRequest.c BootRequest.h | $(OUT)
	$(CC) $(FLAGS) -c $< -o $@
$(OUT)/EarlySplash.o: EarlySplash.c EarlyKeys.h BootRequest.h $(SPLASH)/ProductSplashAssets.h | $(OUT)
	$(CC) $(FLAGS) -c $< -o $@
$(OUT)/EarlyKeys.o: EarlyKeys.c EarlyKeys.h BootSelect.h | $(OUT)
	$(CC) $(FLAGS) -c $< -o $@
$(OUT)/EarlyMmio.o: EarlyMmio.S | $(OUT)
	$(CC) --target=aarch64-linux-gnu -c $< -o $@
$(OUT)/ProductSplash.o: $(SPLASH)/ProductSplash.c $(SPLASH)/ProductSplashAssets.h | $(OUT)
	$(CC) $(FLAGS) -c $< -o $@
$(OUT)/selector.elf: $(OBJS) mojito.ld
	$(LD) -T mojito.ld $(OBJS) -o $@
$(OUT)/selector.bin: $(OUT)/selector.elf
	$(OBJCOPY) -O binary $< $@

.PHONY: all clean
clean:
	rm -rf $(OUT)
