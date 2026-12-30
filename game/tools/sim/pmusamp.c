/* pmusamp.c: pmusamp TID SECONDS EVENT(hex, 0x100 = cycles) PERIOD: the thread's address each PERIOD events, as text "addr" lines */
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
int main(int c,char**v){ struct perf_event_attr a; memset(&a,0,sizeof a); a.size=sizeof a; unsigned ev=strtoul(v[3],0,16);
 a.type=ev==0x100?0:4; a.config=ev==0x100?0:ev; a.sample_period=atoi(v[4]); a.sample_type=PERF_SAMPLE_IP; a.wakeup_events=1000000;
 int f=syscall(SYS_perf_event_open,&a,atoi(v[1]),-1,-1,0); if(f<0){perror("perf");return 1;}
 unsigned n=1<<20; char*m=mmap(0,n+4096,PROT_READ|PROT_WRITE,MAP_SHARED,f,0); if(m==MAP_FAILED){perror("mmap");return 1;}
 usleep(atof(v[2])*1e6); struct perf_event_mmap_page*p=(void*)m; uint64_t h=p->data_head,t=0; char*d=m+4096;
 if(h>n) h=n;
 while(t<h){ struct perf_event_header*e=(void*)(d+t%n); if(!e->size)break; if(e->type==PERF_RECORD_SAMPLE) printf("%llx\n",*(unsigned long long*)(e+1)); t+=e->size; }
 return 0; }
