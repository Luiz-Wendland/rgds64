/* LP64 bank decoding for the BananaOS runtime. ROM records stay big endian;
 * build native structs only after checking every referenced extent. */
#include <string.h>

typedef struct {
    const u8 *ctl, *samples;
    size_t ctl_size, samples_size, used, cap;
    u8 *dest;
    int valid;
} Mk64BankDecode;

static struct AudioBank *mk64_banks[64];

static const u8 *mk64_bank_span(Mk64BankDecode *d, size_t off, size_t len) {
    if (off <= d->ctl_size && len <= d->ctl_size - off) return d->ctl + off;
    d->valid=0;
    return NULL;
}
static void *mk64_bank_take(Mk64BankDecode *d, size_t len) {
    const size_t at=(d->used+7)&~(size_t)7;
    if (at > d->cap || len > d->cap-at) { d->valid=0; return NULL; }
    d->used=at+len;
    return d->dest ? d->dest+at : NULL;
}
static u16 mk64_bank_be16(const u8 *p) {
    return (u16)p[0]<<8 | p[1];
}
static const struct AdsrEnvelope *mk64_bank_envelope(Mk64BankDecode *d,u32 off) {
    if (!off) return NULL;
    if (off & 1) { d->valid=0; return NULL; }
    return (const struct AdsrEnvelope *)mk64_bank_span(d,off,sizeof(struct AdsrEnvelope));
}
static struct AudioBankSound mk64_bank_sound(Mk64BankDecode *d,const u8 *record) {
    struct AudioBankSound result={0};
    const u32 sample_offset=mk64_read_be32(record), tune=mk64_read_be32(record+4);
    memcpy(&result.tuning,&tune,sizeof tune);
    if (!sample_offset) return result;
    const u8 *sample=mk64_bank_span(d,sample_offset,20);
    if (!sample) return result;
    const u32 data_off=mk64_read_be32(sample+4), loop_off=mk64_read_be32(sample+8);
    const u32 book_off=mk64_read_be32(sample+12), len=mk64_read_be32(sample+16);
    if (data_off>d->samples_size || len>d->samples_size-data_off) { d->valid=0; return result; }
    const u8 *loop=mk64_bank_span(d,loop_off,16), *book=mk64_bank_span(d,book_off,8);
    if (!loop || !book) return result;
    const u32 order=mk64_read_be32(book), predictors=mk64_read_be32(book+4);
    const u32 count=mk64_read_be32(loop+8);
    if (!order || order>8 || !predictors || predictors>32 ||
        !mk64_bank_span(d,book_off,8+16*order*predictors) ||
        (count && !mk64_bank_span(d,loop_off,48))) { d->valid=0; return result; }
    struct AudioBankSample *out=mk64_bank_take(d,sizeof *out);
    struct AdpcmLoop *l=mk64_bank_take(d,sizeof *l);
    struct AdpcmBook *b=mk64_bank_take(d,offsetof(struct AdpcmBook,book)+16*order*predictors);
    if (d->dest && out && l && b) {
        l->start=mk64_read_be32(loop);
        l->end=mk64_read_be32(loop+4);
        l->count=count;
        for (unsigned i=0;count && i<16;++i) l->state[i]=(s16)mk64_bank_be16(loop+16+2*i);
        b->order=order;
        b->npredictors=predictors;
        for (unsigned i=0;i<8*order*predictors;++i) b->book[i]=(s16)mk64_bank_be16(book+8+2*i);
        *out=(struct AudioBankSample){.loaded=1,.sampleAddr=(u8*)d->samples+data_off,
            .loop=l,.book=b,.sampleSize=len};
        result.sample=out;
    }
    return result;
}
static struct AudioBank *mk64_decode_bank(Mk64BankDecode *d,unsigned inst,unsigned drums) {
    const u8 *directory=mk64_bank_span(d,0,4+4*inst);
    if (!directory) return NULL;
    const u32 drum_off=mk64_read_be32(directory);
    const u8 *drum_ids=drums ? mk64_bank_span(d,drum_off,4*drums) : NULL;
    if (drums && (!drum_off || !drum_ids)) { d->valid=0; return NULL; }
    struct AudioBank *bank=mk64_bank_take(d,offsetof(struct AudioBank,instruments)+inst*sizeof(void*));
    struct Drum **drum_ptrs=drums ? mk64_bank_take(d,drums*sizeof(void*)) : NULL;
    if (bank) bank->drums=drum_ptrs;
    for (unsigned i=0;d->valid && i<inst;++i) {
        const u32 off=mk64_read_be32(directory+4+4*i);
        if (!off) continue;
        const u8 *s=mk64_bank_span(d,off,32);
        if (!s) break;
        struct Instrument *out=mk64_bank_take(d,sizeof *out);
        struct Instrument instrument={.loaded=1,.normalRangeLo=s[1],.normalRangeHi=s[2],.releaseRate=s[3],
            .envelope=(struct AdsrEnvelope*)mk64_bank_envelope(d,mk64_read_be32(s+4)),
            .lowNotesSound=mk64_bank_sound(d,s+8),.normalNotesSound=mk64_bank_sound(d,s+16),
            .highNotesSound=mk64_bank_sound(d,s+24)};
        if (out) { *out=instrument; bank->instruments[i]=out; }
    }
    for (unsigned i=0;d->valid && i<drums;++i) {
        const u32 off=mk64_read_be32(drum_ids+4*i);
        if (!off) continue;
        const u8 *s=mk64_bank_span(d,off,16);
        if (!s) break;
        struct Drum *out=mk64_bank_take(d,sizeof *out);
        struct Drum drum={.releaseRate=s[0],.pan=s[1],.loaded=1,.sound=mk64_bank_sound(d,s+4),
            .envelope=(struct AdsrEnvelope*)mk64_bank_envelope(d,mk64_read_be32(s+12))};
        if (out) { *out=drum; drum_ptrs[i]=out; }
    }
    return bank;
}
struct AudioBank *mk64_native_bank(s32 id) {
    if (!gAlCtlHeader || !gAlTbl || id<0 || id>=gAlCtlHeader->seqCount ||
        id>=gAlTbl->seqCount || id>=64) return NULL;
    struct CtlEntry *entry=&gCtlEntries[id];
    if (!mk64_banks[id]) {
        const ALSeqData ctl=gAlCtlHeader->seqArray[id];
        ALSeqData tbl=gAlTbl->seqArray[id];
        if (!tbl.len) {
            const uintptr_t alias=(uintptr_t)tbl.offset;
            if (alias>=(unsigned)gAlTbl->seqCount) return NULL;
            tbl=gAlTbl->seqArray[alias];
        }
        if (!ctl.offset || ctl.len<16 || tbl.len<=0 || !tbl.offset) return NULL;
        Mk64BankDecode d={.ctl=ctl.offset+16,.samples=tbl.offset,.ctl_size=ctl.len-16,
            .samples_size=tbl.len,.cap=1024*1024,.valid=1};
        mk64_decode_bank(&d,entry->numInstruments,entry->numDrums);
        if (!d.valid || !d.used) { fprintf(stderr,"audio: native bank %d rejected\n",id); return NULL; }
        const size_t expected=d.used;
        d.dest=calloc(1,expected);
        if (!d.dest) return NULL;
        d.used=0; d.cap=expected;
        struct AudioBank *bank=mk64_decode_bank(&d,entry->numInstruments,entry->numDrums);
        if (!d.valid || !bank || d.used!=expected) { free(d.dest); return NULL; }
        mk64_banks[id]=bank;
    }
    struct AudioBank *b=mk64_banks[id];
    entry->instruments=b->instruments;
    entry->drums=b->drums;
    return b;
}
