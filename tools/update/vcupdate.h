/* Shared by the two halves of VCUPDATE.EXE: updates (vcupdate.c) and reports (vcreport.c). */
#ifndef VCUPDATE_H
#define VCUPDATE_H

extern char vcu_server[];      /* the one server this program talks to */
extern WORD vcu_port;
extern char vcu_folder[];      /* where this program is */

/* Replaces VCUPDATE.LOG, which the next report has in it. */
void vcu_log(const char *what);

/* The window that shows VCREPORT.TXT and sends it. Gives the exit code. */
int vcu_report_window(HINSTANCE instance);
#ifdef VC_TEST_UPDATES
int vcu_report_quiet(void); /* sends it at once. 0: sent, 1: not */
#endif

#endif
