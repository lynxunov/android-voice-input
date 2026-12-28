/* SPDX-License-Identifier: GPL-2.0-or-later
 * Scroll probe (1.3.0, D-PERF-6), LD_PRELOAD into gedit 51.1 or the fork:
 * scrolls the first text view (or the large view) by SB_STEP px per frame
 * for SB_FRAMES frames, then jumps SB_JUMPS times (seeded), and prints the
 * paint time per frame (layout..after-paint) and the frame interval.
 * Under callgrind the statistics are zeroed when scrolling starts.
 * Build: cc -O2 -shared -fPIC -o scroll-probe.so scroll-probe.c $(pkg-config
 *   --cflags --libs gtk+-3.0 libgedit-gtksourceview-300)
 * Run:   SB_ON=1 LD_PRELOAD=./scroll-probe.so ledit --standalone FILE
 */
/* dev tool, LD_PRELOAD: scrolls the first GtkSourceView by SB_STEP px per frame
 * (wheel-like), SB_FRAMES frames, then jumps (scrollbar drag) SB_JUMPS times;
 * prints per-frame paint time (before-paint..after-paint) p50/p95/max. */
#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#if defined(__has_include)
#if __has_include(<valgrind/callgrind.h>)
#include <valgrind/callgrind.h>
#endif
#endif
#ifndef CALLGRIND_ZERO_STATS
#define CALLGRIND_ZERO_STATS
#endif
static GtkWidget *tv; static GtkAdjustment *ladj; static void fsb(GtkWidget*w,gpointer d); static gint64 tlast; static GArray *iv; static GArray *dt, *dj; static gint64 t0; static guint n, mode;
static GtkWindow *mw(void){GtkApplication*a=GTK_APPLICATION(g_application_get_default());return a?gtk_application_get_active_window(a):NULL;}
static void fv(GtkWidget*w,gpointer d){if(tv)return;if(!strcmp(G_OBJECT_TYPE_NAME(w),"GeditObsLargeView")&&gtk_widget_get_mapped(w)){tv=w;fsb(w,NULL);printf("SB widget large\n");return;}if(GTK_IS_SCROLLABLE(w)&&!GTK_IS_VIEWPORT(w)&&!GTK_IS_TREE_VIEW(w)&&gtk_widget_get_mapped(w)){tv=w;printf("SB widget %s\n",G_OBJECT_TYPE_NAME(w));return;}if(GTK_IS_CONTAINER(w))gtk_container_forall(GTK_CONTAINER(w),fv,d);}
static void fsb(GtkWidget*w,gpointer d){if(ladj)return;if(GTK_IS_SCROLLBAR(w)){ladj=gtk_range_get_adjustment(GTK_RANGE(w));return;}if(GTK_IS_CONTAINER(w))gtk_container_forall(GTK_CONTAINER(w),fsb,d);}
static GtkAdjustment *vadj(void){return ladj?ladj:gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(tv));}
static int cmp(const void*a,const void*b){double x=*(double*)a,y=*(double*)b;return x<y?-1:x>y;}
static void rep(const char*nm,GArray*a){if(!a->len)return;qsort(a->data,a->len,sizeof(double),cmp);double s=0;for(guint i=0;i<a->len;i++)s+=g_array_index(a,double,i);
 printf("SB %s n=%u mean=%.2f p50=%.2f p95=%.2f max=%.2f ms\n",nm,a->len,s/a->len,g_array_index(a,double,a->len/2),g_array_index(a,double,(guint)(a->len*0.95)),g_array_index(a,double,a->len-1));}
static void before(GdkFrameClock*c,gpointer d){t0=g_get_monotonic_time();}
static gboolean tick(GtkWidget*w,GdkFrameClock*c,gpointer d);
static void after(GdkFrameClock*c,gpointer d){double ms=(g_get_monotonic_time()-t0)/1000.0;gint64 nw=g_get_monotonic_time();if(mode&&tlast){double i=(nw-tlast)/1000.0;g_array_append_val(iv,i);}tlast=nw;if(mode==1)g_array_append_val(dt,ms);else if(mode==2)g_array_append_val(dj,ms);}
static guint frames,jumps,step;
static gboolean tick(GtkWidget*w,GdkFrameClock*c,gpointer d){GtkAdjustment*a=vadj();
 double up=gtk_adjustment_get_upper(a)-gtk_adjustment_get_page_size(a);
 if(mode==0){mode=1;n=0;}
 if(mode==1){if(n++>=frames){mode=2;n=0;}else{double v=gtk_adjustment_get_value(a)+(ladj?step/20.0:step);if(v>up)v=0;gtk_adjustment_set_value(a,v);}}
 if(mode==2){if(n++>=jumps){rep("wheel",dt);rep("jump",dj);rep("interval",iv);fflush(stdout);exit(0);}gtk_adjustment_set_value(a,up*g_random_double());}
 return G_SOURCE_CONTINUE;}
static gboolean go(gpointer d){GdkFrameClock*c;gtk_container_forall(GTK_CONTAINER(mw()),fv,NULL);if(!tv){printf("SB noview\n");exit(1);}
 c=gtk_widget_get_frame_clock(GTK_WIDGET(tv));g_signal_connect(c,"layout",G_CALLBACK(before),NULL);g_signal_connect(c,"after-paint",G_CALLBACK(after),NULL);
 fprintf(stderr,"SBSTART\n");CALLGRIND_ZERO_STATS;gtk_widget_add_tick_callback(GTK_WIDGET(tv),tick,NULL,NULL);return G_SOURCE_REMOVE;}
static gboolean st(gpointer d){GtkWindow*w=mw();if(!w)return G_SOURCE_CONTINUE;gtk_window_resize(w,1200,1000);g_timeout_add(atoi(g_getenv("SB_WAIT")?:"3000"),go,NULL);return G_SOURCE_REMOVE;}
__attribute__((constructor)) static void init(void){if(!g_getenv("SB_ON"))return;g_random_set_seed(7);dt=g_array_new(0,0,sizeof(double));dj=g_array_new(0,0,sizeof(double));iv=g_array_new(0,0,sizeof(double));
 frames=atoi(g_getenv("SB_FRAMES")?:"400");jumps=atoi(g_getenv("SB_JUMPS")?:"60");step=atoi(g_getenv("SB_STEP")?:"60");g_timeout_add(300,st,NULL);}
