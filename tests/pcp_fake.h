/* pcp_fake.h -- just enough exec/graphics/intuition for copper/piccopper.c's Amiga part on the host (tests/test_pcp.c
   has the functions). The Makefile gives every system include of piccopper.c this file. */
#ifndef PCP_FAKE_H
#define PCP_FAKE_H
#include <stddef.h>
typedef unsigned char UBYTE; typedef unsigned short UWORD; typedef short WORD; typedef int LONG; typedef unsigned int ULONG;
typedef void *APTR;

struct Node { struct Node *ln_Succ, *ln_Pred; UBYTE ln_Type; signed char ln_Pri; char *ln_Name; };
struct List { struct Node *lh_Head, *lh_Tail, *lh_TailPred; };
struct Task { struct Node tc_Node; };
struct MsgPort { struct Node mp_Node; UBYTE mp_Flags, mp_SigBit; struct Task *mp_SigTask; struct List mp_MsgList; };
struct SignalSemaphore { LONG init, nest; };
#define NT_MSGPORT 4
#define PA_IGNORE 2
#define MEMF_PUBLIC 1
#define MEMF_CLEAR 0x10000

struct CopIns { short OpCode; union { struct { short u1, u2; } u4; } u3; };
#define VWAITPOS u3.u4.u1
#define DESTADDR u3.u4.u1
#define HWAITPOS u3.u4.u2
#define DESTDATA u3.u4.u2
#define COPPER_MOVE 0
#define COPPER_WAIT 1
struct CopList { struct CopList *Next; struct CopIns *CopIns, *CopPtr; WORD Count, MaxCount; };
struct UCopList { struct UCopList *Next; struct CopList *FirstCopList, *CopList; };
struct cprlist { UWORD *start; WORD MaxCount; };
struct ColorMap { UBYTE Type; UWORD Count; UWORD *ColorTable, *LowColorBits; };
#define COLORMAP_TYPE_V39 2
struct BitMap { UBYTE Depth; };
struct RasInfo { struct BitMap *BitMap; };
struct ViewPort { struct ViewPort *Next; struct ColorMap *ColorMap; struct CopList *DspIns; struct UCopList *UCopIns;
                  WORD DHeight, DyOffset; UWORD Modes; struct RasInfo *RasInfo; };
struct View { struct ViewPort *ViewPort; struct cprlist *LOFCprList, *SHFCprList; WORD DyOffset; };
struct GfxBase { struct { UWORD lib_Version; } LibNode; struct View *ActiView; UBYTE ChipRevBits0; UWORD system_bplcon0; };
#define GFXF_AA_ALICE 4
#define HIRES 0x8000
#define LACE 4
#define VP_HIDE 0x2000
extern struct GfxBase *GfxBase;

void Forbid(void); void Permit(void);
struct MsgPort *FindPort(const char *); struct Node *FindName(struct List *, const char *);
void AddPort(struct MsgPort *); void RemPort(struct MsgPort *);
struct Task *FindTask(const char *);
void *AllocMem(ULONG, ULONG); void FreeMem(void *, ULONG); void CopyMem(void *, void *, ULONG);
void InitSemaphore(struct SignalSemaphore *); void ObtainSemaphore(struct SignalSemaphore *);
void ReleaseSemaphore(struct SignalSemaphore *);
WORD UCopperListInit(struct UCopList *, WORD); void FreeCopList(struct CopList *);
void copIns(struct UCopList *, WORD op, WORD a, WORD v);
#define CWAIT(u, v, h) copIns(u, COPPER_WAIT, (WORD)(v), (WORD)(h))
#define CMOVE(u, a, v) copIns(u, COPPER_MOVE, (WORD)((size_t)&(a) & 0xfff), (WORD)(v))
#define CEND(u) CWAIT(u, 10000, 255)
LONG GetRGB4(struct ColorMap *, LONG); void GetRGB32(struct ColorMap *, ULONG, ULONG, ULONG *);
void RethinkDisplay(void);
#endif
