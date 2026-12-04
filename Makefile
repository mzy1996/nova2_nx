#---------------------------------------------------------------------------------
# N.O.V.A. 2 HD -- Nintendo Switch wrapper (32-bit / AArch32, android32 / dcr32).
#
# Ships NO game code and NO game assets: the player's own APK supplies
# libnova2.so and their own extracted data supplies the .gla files; both are
# read at run time. Build with ./build.sh (MSYS2 + devkitARM; see build.sh).
#---------------------------------------------------------------------------------
TARGET               := nova2_nx
PORT_NPDM_PROGRAM_ID := 0x01000000000010D4
PORT_NPDM_VERSION    := 1.0.0
# The engine's stack use: Irrlicht + Lua + the game's own recursive loaders.
# The main thread gets 12 MB (the NPDM's main-stack field).
PORT_NPDM_MAIN_STACK := 0xC00000

# The engine loads its .gla archives with many small reads.
PORT_CFLAGS += -DRT_STDIO_READ_BUF=65536
# During bring-up: log the first GL errors of texture/framebuffer calls.
PORT_CFLAGS += -DRT_GL_CHECK=1

include runtime/runtime.mk

# The ExeFS `main` is a 32-bit NSO. devkitPro's elf2nso takes AArch64 only, so
# the port converts its own ELF32: three LZ4 segments, the format elf2nso.c
# writes.
$(BUILD)/$(TARGET).nso: $(TARGET).elf | $(BUILD)
	@echo $(TARGET).nso
	@python3 tools/elf2nso32.py $< $@
