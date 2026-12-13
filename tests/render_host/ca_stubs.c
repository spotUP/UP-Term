/* Link stubs for copper/ca_amiga.c in the render host binary. ca_open returns 0, so a host
 * renderer never runs copper colours and no other stub is reached; the pure pen assignment
 * (copper/ca.c) links for real and has its own test (ONLY=ca). */
long ca_open(void) { return 0; }
long ca_geometry(void) { return 0; }
long ca_pens(void) { return 0; }
long ca_k(void) { return 0; }
long ca_row(void) { return 0; }
long ca_pen(void) { return -1; }
long ca_scroll(void) { return 0; }
long ca_active(void) { return 0; }
long ca_flipped(void) { return 0; }
long ca_lit(void) { return 0; }
long ca_state(void) { return 0; }
long ca_shows(void) { return 0; }
long ca_spare(void) { return 0; } /* never reached: ca_open gives no ca_win on the host */
long ca_close(void) { return 0; }
