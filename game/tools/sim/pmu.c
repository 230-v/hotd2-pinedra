/* pmu.c: the A9's counters for one thread for some seconds: pmu TID SECONDS */
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
static const struct { const char *n; uint32_t t; uint64_t c; } E[] = {
 {"cycles",0,0},{"instr (hw)",0,1},{"L1I refill",4,1},{"L1D refill",4,3},{"L1D access",4,4},{"ITLB refill",4,2},{"DTLB refill",4,5},
 {"br mispred",4,0x10},{"branches",4,0x12},{"instr renamed",4,0x68},{"I$ stall cyc",4,0x60},{"D$ stall cyc",4,0x61},{"main TLB stall",4,0x62},
 {"no dispatch",4,0x66},{"issue empty",4,0x67},{"uTLB I stall",4,0x84},{"uTLB D stall",4,0x85},{"write stall",4,0x81},{"pld stall",4,0x80},{"FP instr",4,0x73},{"NEON instr",4,0x74}};
#define N (sizeof E/sizeof E[0])
#include <sys/ioctl.h>
int main(int c,char**v){ int tid=atoi(v[1]); double s=atof(v[2]);
 for(unsigned i=0;i<N;i++){ int f[2]; uint64_t x[2][3];
  for(int k=0;k<2;k++){ unsigned j=k?i:0; struct perf_event_attr a; memset(&a,0,sizeof a); a.size=sizeof a; a.type=E[j].t; a.config=E[j].c; a.exclude_kernel=c>3;
   a.read_format=PERF_FORMAT_TOTAL_TIME_ENABLED|PERF_FORMAT_TOTAL_TIME_RUNNING; f[k]=syscall(SYS_perf_event_open,&a,tid,-1,-1,0); if(f[k]<0){perror(E[j].n);return 1;} }
  usleep(s*1e6);
  for(int k=0;k<2;k++){ read(f[k],x[k],24); close(f[k]); }
  double cy=x[0][0]*(double)x[0][1]/x[0][2], e=x[1][0]*(double)x[1][1]/x[1][2];
  printf("%-15s %9.2f M/s  %7.4f per cycle   (cycles %6.1f M/s of thread time, ran %.0f%% / %.0f%%)\n",E[i].n,e/s/1e6,e/cy,cy/(x[0][1]/1e3),100.*x[0][2]/x[0][1],100.*x[1][2]/x[1][1]); }
}
