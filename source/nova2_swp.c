/* nova2_swp.c -- the engine's SWP instructions, which a Cortex-A57 cannot run.
 *
 * libnova2.so contains 31 `swp` instructions. SWP/SWPB are deprecated in
 * ARMv7-A and **removed in ARMv8-A**: in AArch32 state on the console's CPU
 * they raise an exception instead of swapping, so the first one reached is a
 * hard crash. They are all that is left of an old libstdc++/boost reference
 * count, compiled for a pre-ARMv6 target:
 *
 *   0x4f3348.. 6 in  glitch::io::CMemoryReadFile::~CMemoryReadFile()  (D2)
 *   0x4f34d0.. 6 in  boost::shared_ptr<char>::reset<char*>(char*)
 *   0x4f3850.. 9 in  glitch::io::CMemoryReadFile::clone(bool) const
 *   0x4f3b54.. 6 in  glitch::io::CMemoryReadFile::~CMemoryReadFile()  (D1)
 *   0x68115c   1 in  std::_Locale_impl::insert_monetary_facets(...)
 *   0x68ae14   1 in  std::priv::__read_float<...>
 *   0x693b58   1 in  std::ios_base::_S_uninitialize()
 *   0x699184   1 in  std::priv::_Messages::do_get(...)
 *
 * Every one is `swp Rd, Rm, [Rn]` -- an atomic exchange of Rm into [Rn], the
 * old value in Rd -- inside a sized function symbol, so they are all real code
 * (the runtime's emu_fixups.c uses the same test for its VCVT/VSWP work).
 *
 * A scan of the whole text finds four more words that match the encoding, and
 * they are NOT SWP: the engine is ARM and Thumb-2 mixed, and a 32-bit word
 * spanning two Thumb halfwords can land on the pattern (0x693b58 reads as
 * `609a` + something, `str r2, [r3, #8]` in Thumb). Thumb-2 has no SWP at
 * all, so the test that separates them is the containing function's symbol:
 * st_value bit 0 set means Thumb, and those words are left alone. The 27 real
 * ones are all in ARM functions.
 *
 * The rewrite. `swp Rd, Rm, [Rn]` is four bytes and has to stay four bytes, so
 * it becomes `bl <stub>`; the stub does the exchange with LDREX/STREX and
 * lands the old value in Rd. A `bl` reaches +-32 MB, so the stubs have to live
 * inside the module -- they go in the unused tail of the engine's own text
 * segment (its last page is mapped RX and holds 1160 bytes past p_memsz that
 * nothing else uses). One stub per distinct (Rd, Rm, Rn): ten of them, 28
 * bytes each, plus a 24-byte helper.
 *
 * Called from port_load() between so_map_writable() and so_finalize(), i.e.
 * while the image is writable at its final address and before the text turns
 * read-only. Nothing to flush: the RX mapping is made after this.
 *
 * MIT.
 */
#include <string.h>
#include <switch.h>

#include "so_util.h"
#include "util.h"

#include "nova2.h"

/* `swp` / `swpb`: cond 0001 0 B 00 Rn Rd 0000 1001 Rm. */
#define SWP_MASK 0x0FB00FF0u
#define SWP_VAL  0x01000090u

/* push {r0, r1, r2, r12, lr} / pop {r0, r1, r2, r12, lr} */
#define INSN_PUSH 0xE92D5007u
#define INSN_POP  0xE8BD5007u
#define INSN_BX_LR 0xE12FFF1Eu
#define INSN_MOV(dst, src) (0xE1A00000u | ((uint32_t)(dst) << 12) | (uint32_t)(src))
#define INSN_BL(from, to) \
  (0xEB000000u | ((((uint32_t)(to) - ((uint32_t)(from) + 8)) >> 2) & 0x00FFFFFFu))

/* r0 = value, r1 = address -> r0 = the old value. Six words:
 *   ldrex r2, [r1] ; strex r3, r0, [r1] ; cmp r3, #0 ; bne -3 ; mov r0, r2 ; bx lr
 * (the encodings are the ones devkitARM's assembler produces for exactly that
 * sequence, checked with objdump rather than written by hand). */
static const uint32_t k_swap_word[6] = {
    0xE1912F9Fu, 0xE1813F90u, 0xE3530000u, 0x1AFFFFFBu, 0xE1A00002u, 0xE12FFF1Eu,
};

/* One stub: 7 words (28 bytes).
 *   push {r0, r1, r2, r12, lr}
 *   mov  r0, Rm          the value to store
 *   mov  r1, Rn          the address
 *   bl   swap_word
 *   mov  Rd, r0          the old value, where the swp would have put it
 *   pop  {r0, r1, r2, r12, lr}
 *   bx   lr
 * Nothing here sets the flags, and r3 (a possible live register) is only
 * touched through the helper's scratch use, restored by the pop. */
#define STUB_WORDS 7
#define STUB_BYTES (STUB_WORDS * 4)

/* Is `va` inside a sized ARM (not Thumb) function symbol of the module? A
 * `swp` only exists in ARM code; the words that match the encoding inside
 * Thumb functions are two halfwords that happen to line up. */
static int in_arm_function(const so_module *mod, uint32_t va) {
  for (int i = 0; i < mod->num_syms; i++) {
    const Elf32_Sym *s = &mod->syms[i];
    if (ELF32_ST_TYPE(s->st_info) != STT_FUNC || s->st_size == 0 || s->st_value == 0)
      continue;
    if (s->st_value & 1u)
      continue; /* Thumb */
    if (va >= s->st_value && va < s->st_value + s->st_size)
      return 1;
  }
  return 0;
}

int nova2_fix_swp(so_module *mod) {
  if (!mod || mod->state != SO_WRITABLE) {
    debugPrintf("[swp] not in the writable phase: nothing done\n");
    return -1;
  }
  const uintptr_t base = (uintptr_t)mod->load_virtbase;
  const Elf32_Phdr *text = NULL;
  for (int i = 0; i < mod->phnum; i++) {
    const Elf32_Phdr *p = &mod->phdr[i];
    if (p->p_type == PT_LOAD && (p->p_flags & PF_X)) {
      text = p;
      break;
    }
  }
  if (!text) {
    debugPrintf("[swp] no executable segment\n");
    return -1;
  }
  const uint32_t text_end = text->p_vaddr + text->p_memsz;
  const uint32_t page_end = (text_end + 0xFFFu) & ~0xFFFu;
  const uint32_t slack = page_end - text_end;

  /* Count first, so the budget check is a fact and not a guess. */
  int sites = 0;
  for (uint32_t off = 0; off + 4 <= text->p_filesz; off += 4) {
    uint32_t w;
    memcpy(&w, (const void *)(base + text->p_vaddr + off), 4);
    if ((w & SWP_MASK) != SWP_VAL)
      continue;
    if (((w >> 12) & 0xF) == 15 || ((w >> 16) & 0xF) == 15 || (w & 0xF) == 15)
      continue;
    if (!in_arm_function(mod, text->p_vaddr + off))
      continue; /* a Thumb function: two halfwords, not a swp */
    sites++;
  }
  if (!sites) {
    debugPrintf("[swp] no SWP instructions in this build\n");
    return 0;
  }

  /* Distinct (Rd, Rm, Rn) triples get one stub each. */
  enum { MAX_STUBS = 32 };
  struct { int rd, rm, rn; uint32_t va; } stubs[MAX_STUBS];
  int nstubs = 0;

  const uint32_t pool_end = text_end + slack;
  uint32_t pool = text_end;
  if (pool + sizeof k_swap_word + STUB_BYTES > pool_end) {
    debugPrintf("[swp] %d sites but only %u bytes of text slack: not patched\n", sites, slack);
    return -1;
  }
  const uint32_t helper_va = pool;
  memcpy((void *)(base + pool), k_swap_word, sizeof k_swap_word);
  pool += sizeof k_swap_word;

  int patched = 0;
  for (uint32_t off = 0; off + 4 <= text->p_filesz; off += 4) {
    const uint32_t site_va = text->p_vaddr + off;
    uint32_t *site = (uint32_t *)(base + site_va);
    const uint32_t w = *site;
    if ((w & SWP_MASK) != SWP_VAL)
      continue;
    const int rd = (int)((w >> 12) & 0xF), rn = (int)((w >> 16) & 0xF), rm = (int)(w & 0xF);
    if (rd == 15 || rn == 15 || rm == 15)
      continue;
    if (!in_arm_function(mod, site_va))
      continue; /* Thumb: not a swp at all */
    if ((w >> 22) & 1) {
      /* SWPB: no byte form is emitted here, and this build has none. */
      debugPrintf("[swp] %08x: SWPB left alone\n", site_va);
      continue;
    }

    uint32_t stub_va = 0;
    for (int i = 0; i < nstubs; i++)
      if (stubs[i].rd == rd && stubs[i].rm == rm && stubs[i].rn == rn) {
        stub_va = stubs[i].va;
        break;
      }
    if (!stub_va) {
      if (nstubs == MAX_STUBS || pool + STUB_BYTES > pool_end) {
        debugPrintf("[swp] %08x: no room left for a stub\n", site_va);
        break;
      }
      stub_va = pool;
      uint32_t *s = (uint32_t *)(base + pool);
      s[0] = INSN_PUSH;
      s[1] = INSN_MOV(0, rm);
      s[2] = INSN_MOV(1, rn);
      s[3] = INSN_BL(stub_va + 12, helper_va);
      s[4] = INSN_MOV(rd, 0);
      s[5] = INSN_POP;
      s[6] = INSN_BX_LR;
      stubs[nstubs].rd = rd;
      stubs[nstubs].rm = rm;
      stubs[nstubs].rn = rn;
      stubs[nstubs].va = stub_va;
      nstubs++;
      pool += STUB_BYTES;
    }

    *site = INSN_BL(site_va, stub_va);
    patched++;
  }

  debugPrintf("[swp] %d of %d SWP instructions rewritten to %d stub(s) in the text slack "
              "(%u bytes used of %u)\n",
              patched, sites, nstubs, pool - text_end, slack);
  if (patched != sites)
    debugPrintf("[swp] note: %d left as SWP -- they will fault if reached\n", sites - patched);
  return patched;
}
