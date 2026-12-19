; nullcatch: resident illegal-instruction catcher. Records up to 4 faults (regs, frame, stacks, task), writes each to
; the serial port, and parks a user-mode faulter in Wait(0) so the machine stays readable. Block address = vector 0x10.
SLOT	equ	640
	move.l	4.w,a6
	move.l	#hend-handler+4*SLOT,d0
	move.l	#$10001,d1
	jsr	-198(a6)		; AllocMem
	tst.l	d0
	beq.s	fail
	move.l	d0,a2
	lea	handler(pc),a0
	move.l	a2,a1
	move.w	#(hend-handler)/2-1,d0
cp:	move.w	(a0)+,(a1)+
	dbf	d0,cp
	lea	getvbr(pc),a5
	jsr	-30(a6)			; Supervisor
	move.l	d0,a3
	jsr	-120(a6)		; Disable
	move.l	$10(a3),old-handler(a2)
	jsr	-636(a6)		; CacheClearU
	move.l	a2,$10(a3)
	jsr	-126(a6)		; Enable
	moveq	#0,d0
	rts
fail:	moveq	#20,d0
	rts
getvbr:	movec	vbr,d0
	rte

handler:
	bra.s	h0
	dc.w	0
old:	dc.l	0			; +4
count:	dc.l	0			; +8
h0:	movem.l	d0-d7/a0-a6,-(sp)
	lea	count(pc),a1
	move.l	(a1),d0
	addq.l	#1,(a1)
	cmp.l	#4,d0
	bcc	norec
	mulu	#SLOT,d0
	lea	hend(pc),a1
	add.l	d0,a1
	move.l	a1,a2			; record start
	move.l	sp,a0
	moveq	#14,d0
r1:	move.l	(a0)+,(a1)+		; d0-a6
	dbf	d0,r1
	moveq	#0,d1
	move.w	(a0)+,d1
	move.l	d1,(a1)+		; SR
	move.l	(a0)+,(a1)+		; PC
	moveq	#0,d1
	move.w	(a0)+,d1
	move.l	d1,(a1)+		; format/vector
	move.l	a0,(a1)+		; SSP before the exception
	moveq	#23,d0
r2:	move.l	(a0)+,(a1)+
	dbf	d0,r2
	move.l	usp,a0
	move.l	a0,(a1)+		; USP
	moveq	#95,d0
r3:	move.l	(a0)+,(a1)+
	dbf	d0,r3
	move.l	4.w,a6
	move.l	276(a6),a0		; ThisTask
	move.l	a0,(a1)+
	move.l	58(a0),(a1)+		; SPLower
	move.l	62(a0),(a1)+		; SPUpper
	moveq	#0,d1
	move.w	294(a6),d1		; IDNestCnt, TDNestCnt
	move.l	d1,(a1)+
	move.l	10(a0),a0
	moveq	#31,d0
r4:	move.b	(a0)+,(a1)+
	dbf	d0,r4
; serial dump: "\nNC " then 160 longs in hex
	lea	$dff000,a4
	moveq	#10,d0
	bsr.s	putc
	moveq	#'N',d0
	bsr.s	putc
	moveq	#'C',d0
	bsr.s	putc
	move.w	#SLOT/4-1,d3
s1:	moveq	#' ',d0
	bsr.s	putc
	move.l	(a2)+,d2
	moveq	#7,d4
s2:	rol.l	#4,d2
	moveq	#15,d0
	and.b	d2,d0
	move.b	hex(pc,d0.w),d0
	bsr.s	putc
	dbf	d4,s2
	dbf	d3,s1
	moveq	#10,d0
	bsr.s	putc
norec:	btst	#5,60(sp)		; supervisor bit of the stacked SR
	bne.s	pass
	lea	park(pc),a0
	move.l	a0,62(sp)
	movem.l	(sp)+,d0-d7/a0-a6
	rte
pass:	movem.l	(sp)+,d0-d7/a0-a6
	move.l	old(pc),-(sp)
	rts
putc:	move.l	#200000,d1
p1:	btst	#5,$18(a4)		; SERDATR TBE (bit 13)
	bne.s	p2
	subq.l	#1,d1
	bne.s	p1
p2:	and.w	#$ff,d0
	or.w	#$100,d0
	move.w	d0,$30(a4)
	rts
hex:	dc.b	'0123456789ABCDEF'
park:	move.l	4.w,a6
	moveq	#0,d0
	jsr	-318(a6)		; Wait
	bra.s	park
	cnop	0,4
hend:
