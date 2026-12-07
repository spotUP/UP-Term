; The first code of vtcon-handler. The handler is built without a C startup:
; AmigaDOS starts it at the first byte of its first code hunk. This object is
; linked first, so that byte jumps to handler_entry wherever the compiler put
; it (a header with a function body included above handler_entry made that
; function the entry, and every CON: window hung, 79872bd).
;
; The CPU guard: a 68020 build (assembled without CPU000) on a 68000/68010
; would stop on its first 68020 instruction (Guru 80000004, XCON-A500-GURU).
; This code is 68000 code: without AFF_68020 in AttnFlags it takes the
; startup packet, fails it (ERROR_OBJECT_WRONG_TYPE) and ends, so the
; open fails cleanly. vtcon-handler.000 (CPU000=1) has no guard.
	section	"CODE",code
	xref	_handler_entry
	ifnd	CPU000
	move.l	4.w,a6
	btst	#1,297(a6)		; AttnFlags+1, AFB_68020
	beq.s	.no020
	endif
	jmp	_handler_entry
	ifnd	CPU000
.no020:	sub.l	a1,a1
	jsr	-294(a6)		; FindTask(0)
	lea	92(a0),a2		; pr_MsgPort
	move.l	a2,a0
	jsr	-384(a6)		; WaitPort
	move.l	a2,a0
	jsr	-372(a6)		; GetMsg: the startup packet's message
	move.l	d0,a1
	move.l	10(a1),a3		; ln_Name: the DosPacket
	clr.l	12(a3)			; dp_Res1 = DOSFALSE
	move.l	#212,16(a3)		; dp_Res2 = ERROR_OBJECT_WRONG_TYPE
	move.l	4(a3),a0		; dp_Port: the reply port
	move.l	a2,4(a3)		; dp_Port = our port (ReplyPkt's form)
	move.l	a3,10(a1)
	jsr	-366(a6)		; PutMsg(reply port, message)
	moveq	#0,d0
	rts
	endif
