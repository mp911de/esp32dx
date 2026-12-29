#define AOT_UCF 0x001u
#define AOT_UPF 0x004u
#define AOT_UAF 0x010u
#define AOT_UZF 0x040u
#define AOT_USF 0x080u
#define AOT_UOF 0x800u
#define AOT_UALL (AOT_UCF | AOT_UPF | AOT_UAF | AOT_UZF | AOT_USF | AOT_UOF)
#define AOT_SAVED 4096

typedef struct { u32 at[2]; u16 value, mask; } AotSaved;
typedef struct { u32 defines, undefines; u8 kind, shadow_length, o16, vector; } AotEffect;
enum { AOT_PLAIN, AOT_PUSHF, AOT_INT, AOT_POPF, AOT_IRET };
enum { AOT_RAN_ONE = 1, AOT_RAN_SHADOW_PAIR = 2 };

static AotSaved aot_saved[AOT_SAVED];
static unsigned aot_nsaved;
static u32 aot_undef;
static unsigned long long aot_undef_saved, aot_undef_masked, aot_undef_final;

static void aot_replay_abort(const char *why)
{
	fprintf(stderr, "Exact replay failed: %s\n", why);
	exit(EXIT_FAILURE);
}

static u32 aot_physical_address(CPUI386 *cpu, int seg, uword off)
{
	OptAddr a;
	if (!translate8r(cpu, &a, seg, off)) aot_replay_abort("address not mapped");
	if (a.addr1 >= AOT_VMEM) aot_replay_abort("address outside RAM");
	return a.addr1;
}

static u8 aot_code_byte(CPUI386 *cpu, u32 off)
{
	uword ip = cpu->next_ip + off;
	if (cpu->code16) ip &= 0xffff;
	return cpu->phys_mem[aot_physical_address(cpu, SEG_CS, ip)];
}

static u32 aot_modrm_length(CPUI386 *cpu, u32 at, bool a16)
{
	u8 m = aot_code_byte(cpu, at), mod = m >> 6, rm = m & 7;
	if (mod == 3) return 1;
	if (a16) return 1 + (mod == 1 ? 1 : mod == 2 || rm == 6 ? 2 : 0);
	u32 n = 1;
	if (rm == 4) {
		if (mod == 0 && (aot_code_byte(cpu, at + 1) & 7) == 5) n += 4;
		n++;
	}
	return n + (mod == 1 ? 1 : mod == 2 || (mod == 0 && rm == 5) ? 4 : 0);
}

static void aot_shift(AotEffect *e, unsigned op, unsigned count, unsigned size)
{
	count &= 31;
	if (!count) return;
	u32 of = count == 1 ? AOT_UOF : 0;
	if (op < 4) {
		bool carry = op < 2 || count % (size + 1);
		e->defines = (carry ? AOT_UCF : 0) | of;
		e->undefines = AOT_UOF & ~of;
		return;
	}
	bool carry = op == 7 || count < size;
	e->defines = AOT_UZF | AOT_USF | AOT_UPF | of | (carry ? AOT_UCF : 0);
	e->undefines = AOT_UAF | (AOT_UOF & ~of) | (carry ? 0 : AOT_UCF);
}

static AotEffect aot_decode_flag_effect(CPUI386 *cpu, u32 start)
{
	AotEffect e = {0, 0, AOT_PLAIN, 0, 0};
	bool o16 = cpu->code16, a16 = cpu->code16, rep = false;
	u32 p = start;
	u8 b = aot_code_byte(cpu, p);
	for (;; b = aot_code_byte(cpu, ++p)) {
		if (b == 0x66) o16 = !cpu->code16;
		else if (b == 0x67) a16 = !cpu->code16;
		else if (b == 0xf2 || b == 0xf3) rep = true;
		else if (b != 0x26 && b != 0x2e && b != 0x36 && b != 0x3e && b != 0x64 && b != 0x65 && b != 0xf0) break;
		if (p - start > 14) aot_replay_abort("prefix run");
	}
	p++;
	e.o16 = o16;
	unsigned size = o16 ? 16 : 32;
	u32 logic_d = AOT_UALL & ~AOT_UAF;
	if (b == 0x0f) {
		b = aot_code_byte(cpu, p++);
		if (b == 0xa4 || b == 0xa5 || b == 0xac || b == 0xad) {
			unsigned count = (b & 1 ? cpu->gprx[1].r8[0] : aot_code_byte(cpu, p + aot_modrm_length(cpu, p, a16))) & 31;
			if (count > size) e.undefines = AOT_UALL;
			else if (count) {
				u32 of = count == 1 ? AOT_UOF : 0;
				e.defines = AOT_UCF | AOT_USF | AOT_UZF | AOT_UPF | of;
				e.undefines = AOT_UAF | (AOT_UOF & ~of);
			}
		} else if (b == 0xa3 || b == 0xab || b == 0xb3 || b == 0xbb || (b == 0xba && (aot_code_byte(cpu, p) >> 3 & 7) >= 4)) {
			e.defines = AOT_UCF;
			e.undefines = AOT_UOF | AOT_USF | AOT_UAF | AOT_UPF;
		} else if (b == 0xbc || b == 0xbd) {
			e.defines = AOT_UZF;
			e.undefines = AOT_UALL & ~AOT_UZF;
		} else if (b == 0xaf) {
			e.defines = AOT_UCF | AOT_UOF;
			e.undefines = AOT_USF | AOT_UZF | AOT_UAF | AOT_UPF;
		} else if (b == 0xb0 || b == 0xb1 || b == 0xc0 || b == 0xc1) e.defines = AOT_UALL;
		else if (b == 0x00 || b == 0x02 || b == 0x03) e.defines = (aot_code_byte(cpu, p) >> 3 & 7) >= 4 || b != 0 ? AOT_UZF : 0;
		else if (b >= 0x20 && b <= 0x23) e.undefines = AOT_UALL;
		return e;
	}
	unsigned group = b >> 3 & 7, reg;
	if (b < 0x40 && (b & 7) < 6) {
		if (group == 1 || group == 4 || group == 6) e.defines = logic_d, e.undefines = AOT_UAF;
		else e.defines = AOT_UALL;
	} else if (b >= 0x80 && b <= 0x83) {
		reg = aot_code_byte(cpu, p) >> 3 & 7;
		if (reg == 1 || reg == 4 || reg == 6) e.defines = logic_d, e.undefines = AOT_UAF;
		else e.defines = AOT_UALL;
	} else if (b >= 0x40 && b <= 0x4f) e.defines = AOT_UALL & ~AOT_UCF;
	else if ((b == 0xfe || b == 0xff) && (aot_code_byte(cpu, p) >> 3 & 7) < 2) e.defines = AOT_UALL & ~AOT_UCF;
	else if (b == 0x84 || b == 0x85 || b == 0xa8 || b == 0xa9) e.defines = logic_d, e.undefines = AOT_UAF;
	else if (b == 0xf6 || b == 0xf7) {
		reg = aot_code_byte(cpu, p) >> 3 & 7;
		if (reg < 2) e.defines = logic_d, e.undefines = AOT_UAF;
		else if (reg == 3) e.defines = AOT_UALL;
		else if (reg == 4 || reg == 5) e.defines = AOT_UCF | AOT_UOF, e.undefines = AOT_USF | AOT_UZF | AOT_UAF | AOT_UPF;
		else if (reg >= 6) e.undefines = AOT_UALL;
	} else if (b == 0x69 || b == 0x6b) e.defines = AOT_UCF | AOT_UOF, e.undefines = AOT_USF | AOT_UZF | AOT_UAF | AOT_UPF;
	else if (b == 0x27 || b == 0x2f) e.defines = AOT_UALL & ~AOT_UOF, e.undefines = AOT_UOF;
	else if (b == 0x37 || b == 0x3f) e.defines = AOT_UAF | AOT_UCF, e.undefines = AOT_UOF | AOT_USF | AOT_UZF | AOT_UPF;
	else if (b == 0xd4 || b == 0xd5) e.defines = AOT_USF | AOT_UZF | AOT_UPF, e.undefines = AOT_UOF | AOT_UAF | AOT_UCF;
	else if (b == 0xc0 || b == 0xc1 || (b >= 0xd0 && b <= 0xd3)) {
		unsigned count = b >= 0xd2 ? cpu->gprx[1].r8[0] : b >= 0xd0 ? 1 : aot_code_byte(cpu, p + aot_modrm_length(cpu, p, a16));
		aot_shift(&e, aot_code_byte(cpu, p) >> 3 & 7, count, b & 1 ? size : 8);
	} else if (b == 0x9e) e.defines = AOT_UALL & ~AOT_UOF;
	else if (b == 0xf8 || b == 0xf9) e.defines = AOT_UCF;
	else if (b == 0xa6 || b == 0xa7 || b == 0xae || b == 0xaf) {
		if (!rep || (a16 ? cpu->gprx[1].r16 : cpu->gprx[1].r32)) e.defines = AOT_UALL;
	} else if (b == 0x63) e.defines = AOT_UZF;
	else if (b == 0x9c) e.kind = AOT_PUSHF;
	else if (b == 0x9d) e.kind = AOT_POPF;
	else if (b == 0xcf) e.kind = AOT_IRET;
	else if (b == 0xcc || b == 0xcd || b == 0xce) {
		e.kind = AOT_INT;
		e.vector = b == 0xcd ? aot_code_byte(cpu, p) : b == 0xcc ? 3 : 4;
	}
	if (b == 0xfb) e.shadow_length = p - start;
	else if (b == 0x17) e.shadow_length = p - start;
	else if (b == 0x8e && (aot_code_byte(cpu, p) >> 3 & 7) == 2) e.shadow_length = p - start + aot_modrm_length(cpu, p, a16);
	return e;
}

static bool aot_wide_gate(CPUI386 *cpu, u8 vector)
{
	OptAddr kind;
	return cpu->cr0 & 1 && translate_laddr(cpu, &kind, 1, cpu->idt.base + vector * 8 + 5, 1, 0) && load8(cpu, &kind) & 8;
}

static AotSaved aot_stack_word(CPUI386 *cpu, u32 above)
{
	AotSaved w = {{0, 0}, 0, 0};
	for (int i = 0; i < 2; i++)
		w.at[i] = aot_physical_address(cpu, SEG_SS, (cpu->gprx[4].r32 + above + i) & cpu->sp_mask);
	w.value = cpu->phys_mem[w.at[0]] | cpu->phys_mem[w.at[1]] << 8;
	return w;
}

static void aot_untrack_overwritten_flags(uword addr, unsigned size)
{
	for (unsigned i = 0; i < aot_nsaved;) {
		AotSaved *w = &aot_saved[i];
		if (w->at[0] - addr < size || w->at[1] - addr < size) *w = aot_saved[--aot_nsaved];
		else i++;
	}
}

static void aot_track_flags_word(AotSaved w)
{
	for (unsigned i = 0; i < aot_nsaved;) {
		if (aot_saved[i].at[0] == w.at[0] || aot_saved[i].at[1] == w.at[0] || aot_saved[i].at[0] == w.at[1]) aot_saved[i] = aot_saved[--aot_nsaved];
		else i++;
	}
	if (!w.mask) return;
	if (aot_nsaved == AOT_SAVED) aot_replay_abort("too many saved flags words");
	aot_saved[aot_nsaved++] = w;
	aot_undef_saved++;
}

static u32 aot_saved_mask(AotSaved w)
{
	for (unsigned i = 0; i < aot_nsaved; i++)
		if (aot_saved[i].at[0] == w.at[0] && aot_saved[i].at[1] == w.at[1] && aot_saved[i].value == w.value) return aot_saved[i].mask;
	return 0;
}

static void aot_undef_summary(void)
{
	fprintf(stderr, "VERIFY-UNDEFINED flags words saved with undefined bits %llu, final compares that needed them %llu, final flags that needed them %llu\n", aot_undef_saved, aot_undef_masked, aot_undef_final);
}

static bool aot_reference_step(CPUI386 *cpu)
{
	static bool registered;
	if (!registered) registered = !atexit(aot_undef_summary);
	aot_wrote = aot_untrack_overwritten_flags;
	AotEffect e = aot_decode_flag_effect(cpu, 0), second = {0, 0, AOT_PLAIN, 0, 0};
	bool shadow_pair = e.shadow_length;
	if (shadow_pair) second = aot_decode_flag_effect(cpu, e.shadow_length);
	const bool sti = shadow_pair && aot_code_byte(cpu, 0) == 0xfb, chain = shadow_pair && second.shadow_length;
	AotEffect third = {0, 0, AOT_PLAIN, 0, 0};
	if (chain) third = aot_decode_flag_effect(cpu, e.shadow_length + second.shadow_length);
	if (third.kind != AOT_PLAIN) aot_replay_abort("flags pushed or popped behind two held instructions");
	const AotEffect *loads = sti ? &second : &e;
	u32 popped = 0;
	if ((!shadow_pair || sti) && (loads->kind == AOT_POPF || loads->kind == AOT_IRET))
		popped = aot_saved_mask(aot_stack_word(cpu, loads->kind == AOT_POPF ? 0 : loads->o16 ? 4 : 8));
	uword sp = cpu->gprx[4].r32;
	u32 before = insns_interp;
	bool ran = cpu_exec1(cpu, 1, cpu->cycle + 1000000);
	u32 count = insns_interp - before;
	if (!ran) return false;
	if (count > (u32)(shadow_pair ? AOT_RAN_SHADOW_PAIR : AOT_RAN_ONE) + chain) aot_replay_abort("one step ran several instructions");
	if (count > AOT_RAN_SHADOW_PAIR) e = third;
	else if (count == AOT_RAN_SHADOW_PAIR) {
		if (!sti && (second.kind == AOT_POPF || second.kind == AOT_IRET)) popped = aot_saved_mask(aot_stack_word(cpu, second.o16 ? -2u : -4u));
		if (!sti && second.kind == AOT_INT) sp = cpu->gprx[4].r32 + (cpu->cr0 & 1 ? 1 : 6);
		e = second;
	}
	aot_undef = (aot_undef & ~(e.defines | e.undefines)) | e.undefines;
	if (e.kind == AOT_POPF || e.kind == AOT_IRET) aot_undef = popped;
	bool pushed = e.kind == AOT_PUSHF || (e.kind == AOT_INT && (cpu->cr0 & 1 ? sp != cpu->gprx[4].r32 : ((sp - cpu->gprx[4].r32) & cpu->sp_mask) == 6));
	if (pushed) {
		AotSaved w = aot_stack_word(cpu, e.kind != AOT_INT ? 0 : aot_wide_gate(cpu, e.vector) ? 8 : 4);
		w.mask = aot_undef;
		aot_track_flags_word(w);
	}
	return true;
}

static bool aot_mem_equal(u8 *mem, const u8 *native)
{
	if (!memcmp(mem, native, AOT_VMEM)) return true;
	static u8 kept[AOT_SAVED][2];
	for (unsigned i = 0; i < aot_nsaved; i++)
		for (int k = 0; k < 2; k++) {
			u32 at = aot_saved[i].at[k];
			u8 bits = aot_saved[i].mask >> (8 * k);
			kept[i][k] = mem[at];
			mem[at] = (mem[at] & ~bits) | (native[at] & bits);
		}
	bool same = !memcmp(mem, native, AOT_VMEM);
	for (unsigned i = aot_nsaved; i--;)
		for (int k = 1; k >= 0; k--) mem[aot_saved[i].at[k]] = kept[i][k];
	aot_undef_masked += same;
	return same;
}
