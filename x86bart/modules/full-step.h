#include "full-frame.h"
typedef NeStep (*BartFullEntry)(NeFrame *,const u8 *,u32);
static bool bart_is_full(const Candidate *c) {
    return c && c->hint.segs[HINT_MODE] == BART_WIN16_FULL;
}
static bool bart_protected(const Candidate *c) {
    return bart_is_ne(c) || bart_is_full(c) || bart_le_kind(c);
}
static const u8 *bart_full_code_at(CPUI386 *cpu,const Candidate *c,u32 ip) {
    u32 limit=cpu->seg[SEG_CS].limit;
    if (!bart_is_full(c) || c->state == BART_DISABLED || ip>=c->hi || limit+1-c->hi>=256 ||
        cpu->seg[SEG_CS].base>0xffffffffu-limit) return NULL;
    const u8 *pc=bart_ne_page(cpu,cpu->seg[SEG_CS].base+ip,1);
    return pc && bart_ne_probe_mode(cpu,&c->hint,ip,pc,1,16) ? pc : NULL;
}
static Candidate *bart_full_candidate(CPUI386 *cpu,u32 ip) {
    if (cpu->cpl!=3 || !cpu->code16 || !(cpu->cr0>>31)) return NULL;
    if (bart_full_code_at(cpu,bart_active,ip)) return bart_active;
    for (unsigned i=0;i<ncandidates;i++) {
        if (&candidates[i]!=bart_active && bart_full_code_at(cpu,&candidates[i],ip)) return &candidates[i];
    }
    return NULL;
}
static bool bart_full_covers(CPUI386 *cpu,u32 ip) {
    return bart_full_candidate(cpu,ip)!=NULL;
}
typedef struct {
    NeFrame guest;
    OptAddr update;
    unsigned long deadline;
    bool update_open;
} BartFullCall;

static bool bart_full_decoded(void) {
    return bart->functions==BART_FULL_CONTRACT_DECODED;
}

static bool bart_copy_words(CPUI386 *cpu,int repeated,unsigned long deadline) {
    OptAddr meml;
    int curr_seg=SEG_DS,adsz16=true,rep=repeated;
    REP_STRING(MOVS_STEPS,MOVS_helper(16))
    return true;
}

static bool bart_compare_bytes(CPUI386 *cpu,unsigned form,unsigned long deadline) {
    OptAddr meml;
    int curr_seg=SEG_DS,adsz16=true,rep=form;
    if (form==1) {
        CMPSb()
    } else {
        SCASb()
    }
    return true;
}

static bool bart_run_string_form(CPUI386 *cpu, unsigned form, unsigned long deadline) {
    OptAddr meml;
    int adsz16 = true, curr_seg = form == 0 ? SEG_SS : SEG_DS;
    int rep = form == 1 || form == 2;
    switch (form) {
    case 0:
        REP_STRING(MOVS_STEPS,MOVS_helper(16))
        break;
    case 1:
        MOVSb()
        break;
    case 2:
        SCASb()
        break;
    case 3:
        REP_STRING(5,LODS_helper(16))
        break;
    default:
        return false;
    }
    return true;
}

static int bart_full_read(NeFrame *f,N32 seg,N32 a,N32 n,N32 *out) {
    CPUI386 *cpu=f->cookie;
    if (bart_full_decoded()) cpu->next_ip=f->ip;
    if (n==NE_ACCESS_OPERAND_WORD) {
        OptAddr operand;
        if (!translate16(cpu,&operand,1,seg,a)) return 0;
        *out=load16(cpu,&operand);
        return 1;
    }
    if (n==NE_ACCESS_UPDATE_WORD) {
        BartFullCall *call=(BartFullCall *)f;
        call->update_open=translate16(f->cookie,&call->update,3,seg,a);
        if (!call->update_open) return 0;
        *out=load16(f->cookie,&call->update);
        return 1;
    }
    if (n==NE_ACCESS_BYTE) { u8 v; if (!cpu_load8(f->cookie,seg,a,&v)) return 0; *out=v; return 1; }
    u16 v; if (n!=NE_ACCESS_WORD || !cpu_load16(f->cookie,seg,a,&v)) return 0; *out=v; return 1;
}
static int bart_full_write(NeFrame *f,N32 seg,N32 a,N32 n,N32 v) {
    CPUI386 *cpu=f->cookie;
    if (bart_full_decoded()) cpu->next_ip=f->ip;
    if (n==NE_ACCESS_UPDATE_WORD) {
        BartFullCall *call=(BartFullCall *)f;
        if (!call->update_open) return 0;
        call->update_open=false;
        store16(f->cookie,&call->update,v);
        return 1;
    }
    return n==NE_ACCESS_BYTE ? cpu_store8(f->cookie,seg,a,v) : n==NE_ACCESS_WORD && cpu_store16(f->cookie,seg,a,v);
}
static int bart_full_control(NeFrame *f,N32 kind,N32 a,N32 b) {
    CPUI386 *cpu=f->cookie;
    if (kind==NE_CONTROL_EXCEPTION) {
        if (a<2) return 1;
        if (a==2) { cpu->excno=EX_DE;cpu->next_ip=f->ip; }
        return 0;
    }
    if (kind==NE_CONTROL_ACCEPT || (kind==NE_CONTROL_ACCEPT_IF_ONE && a==1)) return 1;
    cpu->next_ip=f->ip;
    if (kind==NE_CONTROL_LOAD_FAR_POINTER) {
        unsigned src=a&7,dst=(a>>3)&7;
        if (a>=512 || src>=6 || (dst!=SEG_ES && dst!=SEG_DS)) return 0;
        return __LSEGw_helper(cpu,true,dst,(a>>6)&7,src,b);
    }
    if (kind==NE_CONTROL_COPY_WORDS) {
        if (a>1) return 0;
        return bart_copy_words(cpu,a,((BartFullCall *)f)->deadline);
    }
    if (kind==NE_CONTROL_COMPARE_BYTES) {
        if (a>2) return 0;
        return bart_compare_bytes(cpu,a,((BartFullCall *)f)->deadline);
    }
    if (kind==NE_CONTROL_STRING) return bart_run_string_form(cpu,a,((BartFullCall *)f)->deadline);
    if (kind==NE_CONTROL_JUMP_INDIRECT || kind==NE_CONTROL_CALL_INDIRECT) {
        OptAddr offset,selector;
        if (a>=6 || !segcheck(cpu,1,a,b,4) || !translate16(cpu,&offset,1,a,b) ||
            !translate16(cpu,&selector,1,a,b+2)) return 0;
        a=load16(cpu,&offset);
        b=load16(cpu,&selector);
        kind=kind==NE_CONTROL_CALL_INDIRECT ? NE_CONTROL_CALL : NE_CONTROL_JUMP;
    }
    if (kind==NE_CONTROL_CALL) {
        if (!pmcall(cpu,true,a,b,false)) return 0;
    } else if (kind==NE_CONTROL_JUMP) {
        if (!pmcall(cpu,true,a,b,true)) return 0;
    } else if (kind==NE_CONTROL_INTERRUPT) {
        bool took=false; cpu->ip=cpu->next_ip;
        if (!call_isr(cpu,a,false,0,&took)) return 0;
    } else if (kind==NE_CONTROL_RETURN) {
        if (!pmret(cpu,true,a,false)) return 0;
    } else if (kind==NE_CONTROL_SET_SEGMENT) {
        if (a!=0 && a!=3 && a!=256 && a!=259) return 0;
        if (!set_seg(cpu,a&255,b)) return 0;
        if (a&256) {
            u32 mask=cpu->sp_mask,sp=cpu->gprx[4].r32;
            cpu->gprx[4].r32=(sp&~mask)|((sp+2)&mask);
        }
    } else if (kind==NE_CONTROL_ENTER) return enter_helper(cpu,true,cpu->sp_mask,b,a);
    else return 0;
    return 1;
}
static void bart_drop(void);
#ifdef BUILD_ESP32
extern void *bart_full_load(const char *,size_t *);
#else
static BartFullEntry bart_host_full;
static void *bart_full_load(const char *path,size_t *bytes) {
    static Bart m;
    FILE *f=fopen(path,"rb");if (!f) return NULL;
    u32 outer[4],h[16];u8 hint[128];
    bool ok=fread(outer,1,16,f)==16 && outer[0]==0x54524142 && outer[1]==0x30002 &&
        outer[3]==0x4a000000 && !fseek(f,80,SEEK_SET) && fread(h,1,sizeof h,f)==sizeof h &&
        !fseek(f,208,SEEK_SET) && fread(hint,1,128,f)==128 &&
        !fseek(f,0,SEEK_END) && ftell(f)==80L+outer[2] && bart_full_valid(h,hint,outer[2]);
    fclose(f); if (!ok) return NULL;
    char p[160];snprintf(p,sizeof p,"%s.dylib",path);
    void *lib=dlopen(p,RTLD_NOW|RTLD_LOCAL); if (!lib) return NULL;
    bart_host_full=(BartFullEntry)dlsym(lib,"ne_native");
    if (!bart_host_full) {dlclose(lib);return NULL;}
    bart_full_host_lib=lib;
    memcpy(&m.hint,hint,128);m.generation=h[2];m.abi=3;m.functions=h[5];*bytes=h[15];return &m;
}
#endif
static u32 bart_full_last_cycle;
static int bart_full_step(CPUI386 *cpu,u8 op,unsigned long deadline) {
    u32 ip=cpu->ip;
    Candidate *c=bart_full_candidate(cpu,ip);
    if (!c) return BART_NOT_HANDLED;
    if (bart_active!=c) {
        size_t bytes=0;
        bart_drop();
        if (!bart_hold(bart_full_load(c->path,&bytes)) || memcmp(&bart->hint,&c->hint,sizeof(c->hint)) || c->hi != bart_hint_word(&bart->hint, HINT_NE_LAST) + 1u) {
            bart_drop(); c->state=BART_DISABLED; return BART_NOT_HANDLED;
        }
        bart_active=c;
        printf("BART active %s generation=%u mode=WIN16FULL\n",c->path,(unsigned)bart->generation);
    }
    const u8 *pc=bart_full_code_at(cpu,c,ip);
    if (!pc || *pc!=op || (cpu->ifetch.paddr &&
        (u32)(pc-cpu->phys_mem)!=cpu->ifetch.paddr-1)) return BART_NOT_HANDLED;
    u32 n=c->hi-ip, pg=4096-((cpu->seg[SEG_CS].base+ip)&4095u);
    if (n>15) n=15;
    u8 contiguous[15];
    if (n>pg) {
        const u8 *tail=bart_full_decoded() ?
            bart_ne_lookup(cpu,cpu->seg[SEG_CS].base+ip+pg,n-pg,true) : NULL;
        if (tail) {
            memcpy(contiguous,pc,pg);
            memcpy(contiguous+pg,tail,n-pg);
            pc=contiguous;
        } else n=pg;
    }
    BartFullCall call={.deadline=deadline};
    NeFrame *f=&call.guest;
    refresh_flags(cpu);
    for (unsigned i=0;i<8;i++) f->r[i]=cpu->gprx[i].r32;
    for (unsigned i=0;i<6;i++) f->seg[i]=cpu->seg[i].sel;
    f->ip=ip;f->flags=cpu->flags;f->stackmask=cpu->sp_mask;f->cookie=cpu;
    f->read=bart_full_read;f->write=bart_full_write;f->control=bart_full_control;
#ifdef BUILD_ESP32
    BartFullEntry run=(BartFullEntry)(uintptr_t)((const u32 *)bart)[6];
#else
    BartFullEntry run=bart_host_full;
#endif
    NeStep step=run(f,pc,n);
    if (step==NE_STEP_NOT_TRANSLATED) {bart_full_misses++;return BART_NOT_HANDLED;}
    bart_full_last_cycle=(u32)cpu->cycle;
    insns_interp--;
    if (step<=NE_STEP_FAULT) {bart_full_traps++;return BART_STOP;}
    if (step==NE_STEP_COPY_BACK) {
        for (unsigned i=0;i<8;i++) cpu->gprx[i].r32=f->r[i];
        cpu->flags=f->flags;cpu->cc.mask=0;cpu->next_ip=f->ip;
    }
    cpu->ifetch.paddr=0;cpu->ifetch.laddr=-1;
    insns_native++;bart_calls++;bart_full_retired++;
    return BART_DONE;
}
