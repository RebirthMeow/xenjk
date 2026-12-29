// Spots for the defenders from the flags and the route map alone, for any map (docs/movement/records/2026-12-26-auto-spots.md).
//
// Spots from a formula that works on any map (2026-12-26). Worked out once a map, on first use:
//   ways     the ways from the other flag to this one: the shortest, then others kept off those before, up to WAY_LONGER times as long
//   mines    three floor squares 60-120 u from the flag on its level, in an even triangle, one towards the way in
//   guard    150 u out on the shortest way, 500 u out on the ways, 1000 u out on the shortest, none far below or above the flag
//   ambush   35, 45 and 60% of the way to the other flag, on the ways not much longer than the shortest
// Lengths are walked, by the map's own route graph: floor squares and their links, drops, jumps and pads.
#include "g_local.h"
#include "bot2_graph.h"
#include "bot2_spots.h"

#define WAYS 6
#define WAY_LONGER 1.6f
#define WAY_AMBUSH 1.25f
#define WAY_CELLS 4096
#define WAY_KEEP_OFF 4          // squares round a way that the next one pays WAY_PENALTY for
#define WAY_PENALTY 3.0f
#define SPOT_LEVEL 160.0f       // a guard's spot no further below or above the flag
#define MINE_NEAR 60.0f
#define MINE_FAR 120.0f
#define MINE_APART 150.0f       // further apart than this is no better
#define MINE_SQUARES 96
#define FAR 1e9f

typedef struct {vec3_t at[SPOTS_KINDS][SPOTS_MAX];int count[SPOTS_KINDS];} spots_t;
static spots_t spots[2];
static struct {char graph[64];int cells,start;} built;

typedef struct {
    int n,edges,heapCount,*head,*next,*link;float *cost;   // the arcs into each cell (from its other end), for the way left to the flag
    float *left,*dist;int *from,*heap,*slot;unsigned char *off;
} work_t;

static void At(int cell,vec3_t out) {
    const graphCell_t *c=Graph_Cell(cell);
    VectorSet(out,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
}
static float Apart(int a,int b) {vec3_t p,q;At(a,p);At(b,q);return Distance(p,q);}
static float Flat(const vec3_t a,const vec3_t b) {return sqrtf((a[0]-b[0])*(a[0]-b[0])+(a[1]-b[1])*(a[1]-b[1]));}

static void HeapUp(work_t *w,const float *d,int i) {
    int c=w->heap[i];
    while(i>0 && d[w->heap[(i-1)/2]]>d[c]) {w->heap[i]=w->heap[(i-1)/2];w->slot[w->heap[i]]=i;i=(i-1)/2;}
    w->heap[i]=c;w->slot[c]=i;
}
static int HeapPop(work_t *w,const float *d) {
    int top=w->heap[0],c=w->heap[--w->heapCount],i=0,k;
    w->slot[top]=-1;
    if(!w->heapCount)return top;
    while((k=2*i+1)<w->heapCount) {
        if(k+1<w->heapCount && d[w->heap[k+1]]<d[w->heap[k]])k++;
        if(d[w->heap[k]]>=d[c])break;
        w->heap[i]=w->heap[k];w->slot[w->heap[i]]=i;i=k;
    }
    w->heap[i]=c;w->slot[c]=i;
    return top;
}
// The way left to `goal` from every cell, over the arcs into each; `penalty`: squares marked off cost more. from[]: the next cell on.
static void Field(work_t *w,int goal,int penalty,float *d,int *from) {
    int i,a;
    for(i=0;i<w->n;i++) {d[i]=FAR;w->slot[i]=-1;if(from)from[i]=-1;}
    d[goal]=0;w->heap[0]=goal;w->slot[goal]=0;w->heapCount=1;
    while(w->heapCount) {
        int c=HeapPop(w,d);
        for(a=w->head[c];a>=0;a=w->next[a]) {
            int o=w->link[a];float v=d[c]+w->cost[a]*(penalty && w->off[o]?1+WAY_PENALTY:1);
            if(v>=d[o])continue;
            d[o]=v;if(from)from[o]=c;
            if(w->slot[o]<0) {w->slot[o]=w->heapCount;w->heap[w->heapCount++]=o;}
            HeapUp(w,d,w->slot[o]);
        }
    }
}
static void Arc(work_t *w,int from,int to,float cost) {
    w->link[w->edges]=from;w->cost[w->edges]=cost;w->next[w->edges]=w->head[to];w->head[to]=w->edges++;
}
static void KeepOff(work_t *w,int cell,int steps) {
    const graphCell_t *c=Graph_Cell(cell);int k;
    if(w->off[cell]>steps)return;
    w->off[cell]=(unsigned char)(steps+1);
    if(steps)for(k=0;k<4;k++)if(c->link[k]>=0)KeepOff(w,c->link[k],steps-1);
}
static int Add(spots_t *s,int kind,int max,int cell,float apart) {
    vec3_t p;int i;
    if(cell<0 || s->count[kind]>=max)return 0;
    At(cell,p);
    for(i=0;i<s->count[kind];i++)if(Distance(p,s->at[kind][i])<apart)return 0;
    VectorCopy(p,s->at[kind][s->count[kind]++]);
    return 1;
}
// The square of a way with about `left` still to go, off the ledges where there is one. flag: only about on the flag's level.
static int OnWay(const work_t *w,const int *way,int count,float left,const float *flag) {
    int i,best=-1;float bestV=FAR;
    for(i=0;i<count;i++) {
        const graphCell_t *c=Graph_Cell(way[i]);float v=fabsf(w->left[way[i]]-left)+(c->flags?64:0);
        if(flag && fabsf(c->z-flag[2])>SPOT_LEVEL)continue;
        if(v<bestV) {bestV=v;best=way[i];}
    }
    return bestV<200?best:-1;
}
static void Mines(const work_t *w,spots_t *s,const vec3_t flag,int home,int in) {
    int sq[MINE_SQUARES],n=0,i,a,b,c,best[3]={-1,-1,-1};float bestV=-FAR;vec3_t p[MINE_SQUARES],way;
    for(i=0;i<w->n && n<MINE_SQUARES;i++) {
        const graphCell_t *g=Graph_Cell(i);float d;
        At(i,p[n]);d=Flat(p[n],flag);
        if(d<MINE_NEAR || d>MINE_FAR || fabsf(g->z-Graph_Cell(home)->z)>24 || w->left[i]>2*MINE_FAR+20 ||
           g->link[0]<0 || g->link[1]<0 || g->link[2]<0 || g->link[3]<0)continue;
        sq[n++]=i;
    }
    if(in>=0)At(in,way);
    for(a=0;a<n;a++)for(b=0;b<a;b++) {
        float ab=Flat(p[a],p[b]);
        if(ab<96)continue;
        for(c=0;c<b;c++) {
            float m=min(ab,min(Flat(p[a],p[c]),Flat(p[b],p[c]))),v;
            if(m<96)continue;
            v=min(m,MINE_APART)-.2f*(Flat(p[a],flag)+Flat(p[b],flag)+Flat(p[c],flag));
            if(in>=0)v-=.3f*min(Flat(p[a],way),min(Flat(p[b],way),Flat(p[c],way)));
            if(v>bestV) {bestV=v;best[0]=sq[a];best[1]=sq[b];best[2]=sq[c];}
        }
    }
    for(i=0;i<3;i++)Add(s,SPOTS_MINES,3,best[i],0);
    if(!s->count[SPOTS_MINES])for(i=0;i<n;i++)Add(s,SPOTS_MINES,3,sq[i],96);   // little room: what there is
}
static void Side(work_t *w,spots_t *s,int team,const vec3_t flag,const vec3_t other) {
    static int way[WAYS][WAY_CELLS];int count[WAYS],ways=0,k,i,home=Graph_Nearest(flag,128,96),foe=Graph_Nearest(other,128,96);
    float length[WAYS],shortest;
    memset(s,0,sizeof(*s));
    if(home<0)return;
    Field(w,home,0,w->left,NULL);
    memset(w->off,0,w->n);
    shortest=foe>=0?w->left[foe]:FAR;
    for(k=0;shortest<FAR && k<WAYS;k++) {
        int c,n=0;float len=0;
        Field(w,home,1,w->dist,w->from);
        for(c=foe;c>=0 && n<WAY_CELLS;c=w->from[c]) {if(n)len+=Apart(way[ways][n-1],c);way[ways][n++]=c;}
        for(i=0;i<n;i++)KeepOff(w,way[ways][i],WAY_KEEP_OFF);
        if(len>WAY_LONGER*shortest)continue;
        count[ways]=n;length[ways]=len;ways++;
    }
    if(!ways || !Add(s,SPOTS_GUARD,SPOTS_MAX,OnWay(w,way[0],count[0],150,flag),0)) {
        int best=-1;float v=FAR;
        for(i=0;i<w->n;i++)if(!Graph_Cell(i)->flags && fabsf(w->left[i]-150)<v) {v=fabsf(w->left[i]-150);best=i;}
        Add(s,SPOTS_GUARD,SPOTS_MAX,best,0);
    }
    for(k=0;k<ways && s->count[SPOTS_GUARD]<4;k++)Add(s,SPOTS_GUARD,4,OnWay(w,way[k],count[k],500,flag),250);
    for(k=0;k<ways && !s->count[SPOTS_OUTER];k++)Add(s,SPOTS_OUTER,1,OnWay(w,way[k],count[k],1000,flag),0);
    if(s->count[SPOTS_OUTER])Add(s,SPOTS_GUARD,SPOTS_MAX,Graph_Nearest(s->at[SPOTS_OUTER][0],8,8),250);
    else if(s->count[SPOTS_GUARD]) {VectorCopy(s->at[SPOTS_GUARD][s->count[SPOTS_GUARD]>1],s->at[SPOTS_OUTER][0]);s->count[SPOTS_OUTER]=1;}
    for(k=0;k<ways;k++) {
        static const float part[3]={.6f,.45f,.35f};
        if(length[k]>WAY_AMBUSH*shortest)continue;
        for(i=0;i<3;i++)Add(s,SPOTS_AMBUSH,SPOTS_MAX,OnWay(w,way[k],count[k],part[i]*shortest,NULL),400);
    }
    Mines(w,s,flag,home,ways?OnWay(w,way[0],count[0],300,NULL):-1);
    trap->Print("[SPOTS] team=%s way=%.0f ways=%d mines=%d guard=%d ambush=%d\n",team==TEAM_RED?"red":"blue",shortest<FAR?shortest:-1,ways,
        s->count[SPOTS_MINES],s->count[SPOTS_GUARD],s->count[SPOTS_AMBUSH]);
    for(k=0;k<SPOTS_KINDS;k++)for(i=0;i<s->count[k];i++)trap->Print("[SPOTS] team=%s kind=%d at=%.0f,%.0f,%.0f\n",team==TEAM_RED?"red":"blue",k,
        s->at[k][i][0],s->at[k][i][1],s->at[k][i][2]);
}
static int Flag(const char *name,vec3_t out) {
    gentity_t *flag=G_Find(NULL,FOFS(classname),name);
    if(!flag)return 0;
    VectorCopy(VectorLength(flag->s.origin)>0?flag->s.origin:flag->r.currentOrigin,out);
    return 1;
}
static void Build(void) {
    work_t w;vec3_t red,blue;int i,k,arcs,began=trap->Milliseconds(),edgeCount=Graph_EdgeCount();char *mem;
    memset(spots,0,sizeof(spots));memset(&w,0,sizeof(w));
    if(!Flag("team_CTF_redflag",red) || !Flag("team_CTF_blueflag",blue))return;
    w.n=Graph_CellCount();arcs=4*w.n+edgeCount;
    if((mem=malloc((size_t)w.n*(6*sizeof(int)+1)+(size_t)arcs*3*sizeof(int)))==NULL)return;
    w.head=(int *)mem;w.from=w.head+w.n;w.heap=w.from+w.n;w.slot=w.heap+w.n;w.left=(float *)(w.slot+w.n);w.dist=w.left+w.n;
    w.next=(int *)(w.dist+w.n);w.link=w.next+arcs;w.cost=(float *)(w.link+arcs);w.off=(unsigned char *)(w.cost+arcs);
    for(i=0;i<w.n;i++)w.head[i]=-1;
    for(i=0;i<w.n;i++)for(k=0;k<4;k++)if(Graph_Cell(i)->link[k]>=0)Arc(&w,i,Graph_Cell(i)->link[k],Apart(i,Graph_Cell(i)->link[k]));
    for(i=0;i<edgeCount;i++) {
        const graphEdge_t *e=Graph_Edge(i);
        if(e && !e->disabled && e->from>=0 && e->to>=0)Arc(&w,e->from,e->to,Distance(e->takeoff,e->landing));
    }
    Side(&w,&spots[0],TEAM_RED,red,blue);Side(&w,&spots[1],TEAM_BLUE,blue,red);
    free(mem);
    trap->Print("[SPOTS] built cells=%d ms=%d\n",w.n,trap->Milliseconds()-began);
}
int Bot2_AutoSpots(int team,int kind,vec3_t *out,int max) {
    int i;const spots_t *s;
    if((team!=TEAM_RED && team!=TEAM_BLUE) || kind<0 || kind>=SPOTS_KINDS || Graph_CellCount()<=0)return 0;
    if(built.cells!=Graph_CellCount() || built.start!=level.startTime || strcmp(built.graph,Graph_Identity())) {
        Q_strncpyz(built.graph,Graph_Identity(),sizeof(built.graph));built.cells=Graph_CellCount();built.start=level.startTime;
        Build();
    }
    s=&spots[team==TEAM_BLUE];
    for(i=0;i<s->count[kind] && i<max;i++)VectorCopy(s->at[kind][i],out[i]);
    return i;
}
