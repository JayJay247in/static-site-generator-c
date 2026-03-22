/*
 * ============================================================
 *  STATIC SITE GENERATOR IN C
 *  C Projects Series — Project #15
 *
 *  Pipeline: .md/.txt files → Markdown parser → Template
 *            injection → .html output files
 *
 *  Markdown:   # h1-h6, **bold**, *italic*, `code`,
 *              [link](url), ![img](src), --- hr,
 *              ```code blocks```, > blockquote,
 *              - unordered lists, 1. ordered lists
 *  Templates:  {{content}} {{title}} {{site_name}}
 *              {{author}} {{date}} {{nav}} {{filename}}
 *  Config:     site.cfg  (key = value, # comments)
 *  Auto-nav:   builds <nav> from all registered pages
 *  Assets:     copies css/ js/ img/ to output dir
 *  CLI flags:  --clean --incremental --help
 *
 *  Compile: gcc ssg.c -o ssg -Wall
 *  Run:     ./ssg                           (content/ -> public/)
 *           ./ssg input/ output/
 *           ./ssg input/ output/ --clean
 * ============================================================
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <ctype.h>
#include <unistd.h>

/* ──────────────────────────────────────────
   CONSTANTS
────────────────────────────────────────── */
#define MAX_PATH        512
#define MAX_LINE        1024
#define MAX_CONTENT     65536    /* 64 KB per page       */
#define MAX_PAGES       128
#define MAX_CONFIG      32
#define MAX_CONFIG_KEY  64
#define MAX_CONFIG_VAL  256

/* ──────────────────────────────────────────
   CONFIG
────────────────────────────────────────── */
typedef struct { char key[MAX_CONFIG_KEY]; char val[MAX_CONFIG_VAL]; } Cfg;
static Cfg config[MAX_CONFIG];
static int config_count = 0;

const char *cfg(const char *key, const char *def) {
    for (int i = 0; i < config_count; i++)
        if (!strcmp(config[i].key, key)) return config[i].val;
    return def;
}
void cfg_set(const char *k, const char *v) {
    for (int i = 0; i < config_count; i++) {
        if (!strcmp(config[i].key, k)) {
            strncpy(config[i].val, v, MAX_CONFIG_VAL-1); return;
        }
    }
    if (config_count < MAX_CONFIG) {
        strncpy(config[config_count].key, k, MAX_CONFIG_KEY-1);
        strncpy(config[config_count].val, v, MAX_CONFIG_VAL-1);
        config_count++;
    }
}

void load_config(const char *dir) {
    cfg_set("site_name", "My Site");
    cfg_set("site_desc", "Built with SSG in C");
    cfg_set("author",    "Author");
    cfg_set("base_url",  "");

    char path[MAX_PATH];
    snprintf(path, MAX_PATH, "%s/site.cfg", dir);
    FILE *fp = fopen(path, "r");
    if (!fp) return;

    char line[MAX_LINE];
    while (fgets(line, sizeof(line), fp)) {
        int len = (int)strlen(line);
        while (len > 0 && (line[len-1]=='\n'||line[len-1]=='\r'||
                           line[len-1]==' ')) line[--len]='\0';
        if (!line[0] || line[0]=='#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line, *v = eq+1;
        while (isspace(*k)) k++;
        while (isspace(*v)) v++;
        int kl = (int)strlen(k);
        while (kl > 0 && isspace(k[kl-1])) k[--kl]='\0';
        cfg_set(k, v);
    }
    fclose(fp);
}

/* ──────────────────────────────────────────
   PAGE REGISTRY
────────────────────────────────────────── */
typedef struct {
    char slug[MAX_PATH];
    char title[256];
    char filename[MAX_PATH];
} Page;
static Page pages[MAX_PAGES];
static int  page_count = 0;

/* ──────────────────────────────────────────
   UTILITIES
────────────────────────────────────────── */
void strip_trail(char *s) {
    int l = (int)strlen(s);
    while (l > 0 && (s[l-1]=='\n'||s[l-1]=='\r'||s[l-1]==' '||s[l-1]=='\t'))
        s[--l]='\0';
}

void change_ext(const char *in, char *out, const char *ext) {
    strncpy(out, in, MAX_PATH-1);
    char *dot = strrchr(out, '.');
    if (dot) strcpy(dot, ext); else strncat(out, ext, MAX_PATH-strlen(out)-1);
}

void get_slug(const char *fn, char *slug) {
    strncpy(slug, fn, MAX_PATH-1);
    char *dot = strrchr(slug, '.'); if (dot) *dot='\0';
}

void get_date(char *buf, int sz) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(buf, sz, "%B %d, %Y", t);
}

time_t file_mtime(const char *path) {
    struct stat st;
    return (stat(path, &st)==0) ? st.st_mtime : 0;
}

void ensure_dir(const char *p) { mkdir(p, 0755); }

void copy_file(const char *src, const char *dst) {
    FILE *in=fopen(src,"rb"), *out=fopen(dst,"wb");
    if (!in||!out) { if(in)fclose(in); if(out)fclose(out); return; }
    char buf[4096]; size_t n;
    while ((n=fread(buf,1,sizeof(buf),in))>0) fwrite(buf,1,n,out);
    fclose(in); fclose(out);
}

/* ============================================================
   MARKDOWN INLINE PARSER
   Handles: **bold** *italic* `code` [link](url) ![img](src)
            HTML escaping for < > &
   ============================================================ */
void parse_inline(const char *src, char *out, int out_sz) {
    int si=0, di=0, sl=(int)strlen(src);
    while (si < sl && di < out_sz-8) {
        char c = src[si];

        /* Images: ![alt](url) */
        if (c=='!' && src[si+1]=='[') {
            char alt[256]={0}, url[512]={0};
            int j=si+2, k=0;
            while (src[j]&&src[j]!=']'&&k<255) alt[k++]=src[j++];
            if (src[j]==']'&&src[j+1]=='(') {
                j+=2; k=0;
                while (src[j]&&src[j]!=')'&&k<511) url[k++]=src[j++];
                if (src[j]==')') {
                    di+=snprintf(out+di,out_sz-di,"<img src=\"%s\" alt=\"%s\">",url,alt);
                    si=j+1; continue;
                }
            }
        }

        /* Links: [text](url) */
        if (c=='[') {
            char text[256]={0}, url[512]={0};
            int j=si+1, k=0;
            while (src[j]&&src[j]!=']'&&k<255) text[k++]=src[j++];
            if (src[j]==']'&&src[j+1]=='(') {
                j+=2; k=0;
                while (src[j]&&src[j]!=')'&&k<511) url[k++]=src[j++];
                if (src[j]==')') {
                    di+=snprintf(out+di,out_sz-di,"<a href=\"%s\">%s</a>",url,text);
                    si=j+1; continue;
                }
            }
        }

        /* Bold: **text** */
        if (c=='*'&&src[si+1]=='*') {
            const char *end=strstr(src+si+2,"**");
            if (end) {
                char inner[256]={0};
                int il=(int)(end-(src+si+2));
                if (il<255) {
                    strncpy(inner,src+si+2,il);
                    di+=snprintf(out+di,out_sz-di,"<strong>%s</strong>",inner);
                    si=(int)(end-src)+2; continue;
                }
            }
        }

        /* Italic: *text* */
        if (c=='*'&&src[si+1]!='*') {
            const char *end=strchr(src+si+1,'*');
            if (end&&*(end+1)!='*') {
                char inner[256]={0};
                int il=(int)(end-(src+si+1));
                if (il<255) {
                    strncpy(inner,src+si+1,il);
                    di+=snprintf(out+di,out_sz-di,"<em>%s</em>",inner);
                    si=(int)(end-src)+1; continue;
                }
            }
        }

        /* Inline code: `code` */
        if (c=='`') {
            const char *end=strchr(src+si+1,'`');
            if (end) {
                char inner[256]={0};
                int il=(int)(end-(src+si+1));
                if (il<255) {
                    strncpy(inner,src+si+1,il);
                    di+=snprintf(out+di,out_sz-di,"<code>%s</code>",inner);
                    si=(int)(end-src)+1; continue;
                }
            }
        }

        /* HTML escape */
        if (c=='<') { memcpy(out+di,"&lt;",4); di+=4; si++; continue; }
        if (c=='>') { memcpy(out+di,"&gt;",4); di+=4; si++; continue; }
        if (c=='&') { memcpy(out+di,"&amp;",5); di+=5; si++; continue; }

        out[di++]=c; si++;
    }
    out[di]='\0';
}

/* ============================================================
   MARKDOWN BLOCK PARSER
   Converts full .md source to HTML string.
   Returns page title (first h1 found).
   ============================================================ */
void parse_markdown(const char *src, char *html, int html_sz, char *title) {
    char *buf = malloc(strlen(src)+1);
    strcpy(buf, src);

    /* Split into lines */
    char *lp[4096]; int lc=0;
    for (char *p=buf; *p&&lc<4095; ) {
        lp[lc++]=p;
        char *nl=strchr(p,'\n');
        if (!nl) break;
        *nl='\0'; p=nl+1;
    }

    int di=0, in_ul=0, in_ol=0, in_code=0, in_bq=0, title_found=0;
    char ibuf[MAX_LINE*2];

    for (int i=0; i<lc&&di<html_sz-512; i++) {
        char *line=lp[i];
        int ll=(int)strlen(line);
        while (ll>0&&(line[ll-1]=='\r'||line[ll-1]==' ')) line[--ll]='\0';

        /* Code fence ``` */
        if (!strncmp(line,"```",3)) {
            if (!in_code) {
                const char *lang=line+3;
                if (*lang) di+=snprintf(html+di,html_sz-di,"<pre><code class=\"language-%s\">",lang);
                else       di+=snprintf(html+di,html_sz-di,"<pre><code>");
                in_code=1;
            } else {
                di+=snprintf(html+di,html_sz-di,"</code></pre>\n");
                in_code=0;
            }
            continue;
        }
        if (in_code) {
            for (char *ch=line; *ch&&di<html_sz-8; ch++) {
                if (*ch=='<') di+=snprintf(html+di,html_sz-di,"&lt;");
                else if (*ch=='>') di+=snprintf(html+di,html_sz-di,"&gt;");
                else if (*ch=='&') di+=snprintf(html+di,html_sz-di,"&amp;");
                else html[di++]=*ch;
            }
            html[di++]='\n'; continue;
        }

        /* Horizontal rule */
        if (!strcmp(line,"---")||!strcmp(line,"***")) {
            if (in_ul){di+=snprintf(html+di,html_sz-di,"</ul>\n");in_ul=0;}
            if (in_ol){di+=snprintf(html+di,html_sz-di,"</ol>\n");in_ol=0;}
            di+=snprintf(html+di,html_sz-di,"<hr>\n"); continue;
        }

        /* Headings h1-h6 */
        if (line[0]=='#') {
            int lv=0;
            while (line[lv]=='#'&&lv<6) lv++;
            if (line[lv]==' ') {
                if (in_ul){di+=snprintf(html+di,html_sz-di,"</ul>\n");in_ul=0;}
                if (in_ol){di+=snprintf(html+di,html_sz-di,"</ol>\n");in_ol=0;}
                parse_inline(line+lv+1,ibuf,sizeof(ibuf));
                if (lv==1&&!title_found&&title) { strncpy(title,line+2,255); title_found=1; }
                /* Anchor from text */
                char anchor[128]={0}; int ai=0;
                for (const char *t=line+lv+1; *t&&ai<126; t++) {
                    if (isalnum(*t)) anchor[ai++]=tolower(*t);
                    else if (*t==' ') anchor[ai++]='-';
                }
                di+=snprintf(html+di,html_sz-di,"<h%d id=\"%s\">%s</h%d>\n",lv,anchor,ibuf,lv);
                continue;
            }
        }

        /* Blockquote */
        if (line[0]=='>') {
            if (!in_bq){di+=snprintf(html+di,html_sz-di,"<blockquote>\n");in_bq=1;}
            parse_inline(line[1]==' '?line+2:line+1,ibuf,sizeof(ibuf));
            di+=snprintf(html+di,html_sz-di,"<p>%s</p>\n",ibuf); continue;
        } else if (in_bq){di+=snprintf(html+di,html_sz-di,"</blockquote>\n");in_bq=0;}

        /* Unordered list */
        if ((line[0]=='-'||line[0]=='*')&&line[1]==' ') {
            if (in_ol){di+=snprintf(html+di,html_sz-di,"</ol>\n");in_ol=0;}
            if (!in_ul){di+=snprintf(html+di,html_sz-di,"<ul>\n");in_ul=1;}
            parse_inline(line+2,ibuf,sizeof(ibuf));
            di+=snprintf(html+di,html_sz-di,"  <li>%s</li>\n",ibuf); continue;
        }

        /* Ordered list */
        if (isdigit(line[0])&&line[1]=='.'&&line[2]==' ') {
            if (in_ul){di+=snprintf(html+di,html_sz-di,"</ul>\n");in_ul=0;}
            if (!in_ol){di+=snprintf(html+di,html_sz-di,"<ol>\n");in_ol=1;}
            parse_inline(line+3,ibuf,sizeof(ibuf));
            di+=snprintf(html+di,html_sz-di,"  <li>%s</li>\n",ibuf); continue;
        }

        /* Close open lists */
        if (in_ul){di+=snprintf(html+di,html_sz-di,"</ul>\n");in_ul=0;}
        if (in_ol){di+=snprintf(html+di,html_sz-di,"</ol>\n");in_ol=0;}

        /* Blank line */
        if (ll==0){di+=snprintf(html+di,html_sz-di,"\n");continue;}

        /* Paragraph */
        parse_inline(line,ibuf,sizeof(ibuf));
        di+=snprintf(html+di,html_sz-di,"<p>%s</p>\n",ibuf);
    }

    if (in_ul) di+=snprintf(html+di,html_sz-di,"</ul>\n");
    if (in_ol) di+=snprintf(html+di,html_sz-di,"</ol>\n");
    if (in_bq) di+=snprintf(html+di,html_sz-di,"</blockquote>\n");
    if (in_code) di+=snprintf(html+di,html_sz-di,"</code></pre>\n");
    html[di]='\0';
    free(buf);
}

/* ============================================================
   TEMPLATE ENGINE
   Replaces all {{key}} placeholders in the template file.
   ============================================================ */
void apply_template(const char *tmpl_path, const char *content,
                    const char *page_title, const char *slug,
                    const char *nav, char *output, int out_sz) {
    char date[64]; get_date(date,sizeof(date));
    int di=0;

    FILE *fp = fopen(tmpl_path,"r");
    if (!fp) {
        /* Minimal fallback HTML */
        di+=snprintf(output+di,out_sz-di,
            "<!DOCTYPE html><html><head><meta charset=\"UTF-8\">"
            "<title>%s</title></head><body><nav>%s</nav>"
            "<main>%s</main></body></html>\n",
            page_title, nav, content);
        return;
    }

    char line[MAX_LINE];
    while (fgets(line,sizeof(line),fp)&&di<out_sz-4096) {
        if (!strstr(line,"{{")) {
            int ll=(int)strlen(line);
            if (di+ll<out_sz-1){memcpy(output+di,line,ll);di+=ll;}
            continue;
        }
        /* Replace placeholders in this line */
        char rep[MAX_LINE*8]={0}; int ri=0;
        for (int ci=0; line[ci]&&ri<(int)sizeof(rep)-1024; ) {
            if (line[ci]=='{'&&line[ci+1]=='{') {
                char *close=strstr(line+ci+2,"}}");
                if (!close){rep[ri++]=line[ci++];continue;}
                int kl=(int)(close-(line+ci+2));
                char key[64]={0}; strncpy(key,line+ci+2,kl<63?kl:63);
                const char *rv="";
                if (!strcmp(key,"content"))   rv=content;
                else if (!strcmp(key,"title"))     rv=page_title;
                else if (!strcmp(key,"site_name")) rv=cfg("site_name","My Site");
                else if (!strcmp(key,"site_desc")) rv=cfg("site_desc","");
                else if (!strcmp(key,"author"))    rv=cfg("author","");
                else if (!strcmp(key,"date"))      rv=date;
                else if (!strcmp(key,"filename"))  rv=slug;
                else if (!strcmp(key,"nav"))       rv=nav;
                int rl=(int)strlen(rv);
                if (ri+rl<(int)sizeof(rep)-2){memcpy(rep+ri,rv,rl);ri+=rl;}
                ci=(int)(close-line)+2;
            } else { rep[ri++]=line[ci++]; }
        }
        rep[ri]='\0';
        int rl=(int)strlen(rep);
        if (di+rl<out_sz-1){memcpy(output+di,rep,rl);di+=rl;}
    }
    fclose(fp);
    output[di]='\0';
}

/* ──────────────────────────────────────────
   AUTO-NAV BUILDER
────────────────────────────────────────── */
void build_nav(char *nav, int nav_sz, const char *current_slug) {
    int di=0;
    di+=snprintf(nav+di,nav_sz-di,"<ul class=\"nav\">\n");
    for (int i=0;i<page_count;i++) {
        int active=!strcmp(pages[i].slug,current_slug);
        di+=snprintf(nav+di,nav_sz-di,
            "  <li%s><a href=\"%s\">%s</a></li>\n",
            active?" class=\"active\"":"",
            pages[i].filename,
            pages[i].title[0]?pages[i].title:pages[i].slug);
    }
    di+=snprintf(nav+di,nav_sz-di,"</ul>\n");
    nav[di]='\0';
}

/* ──────────────────────────────────────────
   FIRST PASS — register pages for nav
────────────────────────────────────────── */
void first_pass(const char *input_dir) {
    DIR *d=opendir(input_dir); if(!d) return;
    struct dirent *e;
    while ((e=readdir(d))!=NULL&&page_count<MAX_PAGES) {
        const char *n=e->d_name;
        if (n[0]=='.'||!strstr(n,".md")&&!strstr(n,".txt")) continue;
        if (!strcmp(n,"site.cfg")) continue;
        char slug[MAX_PATH],html[MAX_PATH],title[256]={0};
        get_slug(n,slug);
        change_ext(n,html,".html");
        char path[MAX_PATH]; snprintf(path,MAX_PATH,"%s/%s",input_dir,n);
        FILE *fp=fopen(path,"r");
        if (fp) {
            char line[MAX_LINE];
            while (fgets(line,sizeof(line),fp)) {
                strip_trail(line);
                if (line[0]=='#'&&line[1]==' '){strncpy(title,line+2,255);break;}
            }
            fclose(fp);
        }
        if (!title[0]) strncpy(title,slug,255);
        strncpy(pages[page_count].slug,    slug, MAX_PATH-1);
        strncpy(pages[page_count].title,   title,255);
        strncpy(pages[page_count].filename,html, MAX_PATH-1);
        page_count++;
    }
    closedir(d);
    /* Sort: index first */
    for (int i=0;i<page_count-1;i++)
        for (int j=i+1;j<page_count;j++) {
            int swap=0;
            if (!strcmp(pages[j].slug,"index")) swap=1;
            else if (strcmp(pages[i].slug,"index")&&strcmp(pages[i].slug,pages[j].slug)>0) swap=1;
            if (swap){Page t=pages[i];pages[i]=pages[j];pages[j]=t;}
        }
}

/* ──────────────────────────────────────────
   COPY ASSETS
────────────────────────────────────────── */
void copy_assets(const char *src_dir, const char *dst_dir) {
    const char *dirs[]={"css","js","img","fonts",NULL};
    for (int i=0;dirs[i];i++) {
        char src[MAX_PATH],dst[MAX_PATH];
        snprintf(src,MAX_PATH,"%s/%s",src_dir,dirs[i]);
        snprintf(dst,MAX_PATH,"%s/%s",dst_dir,dirs[i]);
        DIR *d=opendir(src); if(!d) continue;
        ensure_dir(dst);
        struct dirent *e;
        while ((e=readdir(d))!=NULL) {
            if (e->d_name[0]=='.') continue;
            char sf[MAX_PATH],df[MAX_PATH];
            snprintf(sf,MAX_PATH,"%s/%s",src,e->d_name);
            snprintf(df,MAX_PATH,"%s/%s",dst,e->d_name);
            copy_file(sf,df);
        }
        closedir(d);
        printf("  [assets] Copied %s/\n",dirs[i]);
    }
}

/* ──────────────────────────────────────────
   GENERATE DEFAULT FILES (scaffold)
────────────────────────────────────────── */
void gen_defaults(const char *input_dir) {
    char p[MAX_PATH];

    /* site.cfg */
    snprintf(p,MAX_PATH,"%s/site.cfg",input_dir);
    if (access(p,F_OK)!=0) {
        FILE *f=fopen(p,"w");
        if (f) {
            fputs("site_name = My Awesome Site\n"
                  "site_desc = Built with SSG in C — Project #15\n"
                  "author    = Your Name\n",f);
            fclose(f); printf("  [init] Created site.cfg\n");
        }
    }

    /* template/base.html */
    snprintf(p,MAX_PATH,"%s/template",input_dir); ensure_dir(p);
    snprintf(p,MAX_PATH,"%s/template/base.html",input_dir);
    if (access(p,F_OK)!=0) {
        FILE *f=fopen(p,"w");
        if (f) {
            fputs(
"<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n"
"  <meta charset=\"UTF-8\">\n"
"  <meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
"  <title>{{title}} — {{site_name}}</title>\n"
"  <link rel=\"stylesheet\" href=\"css/style.css\">\n"
"</head>\n<body>\n"
"  <header><div class=\"header-inner\">\n"
"    <a class=\"site-title\" href=\"index.html\">{{site_name}}</a>\n"
"    <nav>{{nav}}</nav>\n"
"  </div></header>\n"
"  <main><article>\n{{content}}\n  </article></main>\n"
"  <footer><p>{{site_name}} &mdash; {{author}} &mdash; {{date}}</p></footer>\n"
"</body>\n</html>\n",f);
            fclose(f); printf("  [init] Created template/base.html\n");
        }
    }

    /* css/style.css */
    snprintf(p,MAX_PATH,"%s/css",input_dir); ensure_dir(p);
    snprintf(p,MAX_PATH,"%s/css/style.css",input_dir);
    if (access(p,F_OK)!=0) {
        FILE *f=fopen(p,"w");
        if (f) {
            fputs(
"*,*::before,*::after{box-sizing:border-box;margin:0;padding:0}\n"
"body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',sans-serif;"
"line-height:1.7;color:#333;background:#fff}\n"
"header{background:#1a1a2e;color:#fff;padding:1rem 2rem;"
"position:sticky;top:0;z-index:100}\n"
".header-inner{max-width:900px;margin:0 auto;"
"display:flex;justify-content:space-between;align-items:center}\n"
".site-title{color:#e94560;font-size:1.4rem;font-weight:700;text-decoration:none}\n"
"nav ul.nav{list-style:none;display:flex;gap:1.5rem}\n"
"nav ul.nav li a{color:#ccc;text-decoration:none;font-size:.95rem}\n"
"nav ul.nav li a:hover,nav ul.nav li.active a{color:#e94560}\n"
"main{max-width:900px;margin:3rem auto;padding:0 2rem}\n"
"article{max-width:720px}\n"
"h1,h2,h3,h4,h5,h6{margin:2rem 0 .8rem;line-height:1.3;color:#1a1a2e}\n"
"h1{font-size:2.2rem;border-bottom:3px solid #e94560;padding-bottom:.5rem}\n"
"h2{font-size:1.6rem}h3{font-size:1.3rem}\n"
"p{margin:1rem 0}\n"
"a{color:#e94560;text-decoration:none}a:hover{text-decoration:underline}\n"
"code{font-family:Consolas,monospace;background:#f4f4f4;"
"padding:.1rem .4rem;border-radius:3px;font-size:.9em}\n"
"pre{background:#1a1a2e;color:#cdd3de;padding:1.5rem;"
"border-radius:8px;overflow-x:auto;margin:1.5rem 0}\n"
"pre code{background:none;padding:0;color:inherit;font-size:.9rem}\n"
"blockquote{border-left:4px solid #e94560;padding:.5rem 1.5rem;"
"margin:1.5rem 0;background:#fef9f9}\n"
"ul,ol{margin:1rem 0 1rem 2rem}li{margin:.3rem 0}\n"
"hr{border:none;border-top:2px solid #eee;margin:2rem 0}\n"
"img{max-width:100%;border-radius:4px}\n"
"footer{text-align:center;padding:2rem;color:#888;"
"font-size:.85rem;border-top:1px solid #eee;margin-top:4rem}\n",f);
            fclose(f); printf("  [init] Created css/style.css\n");
        }
    }

    /* index.md */
    snprintf(p,MAX_PATH,"%s/index.md",input_dir);
    if (access(p,F_OK)!=0) {
        FILE *f=fopen(p,"w");
        if (f) {
            fputs(
"# Welcome to My Site\n\n"
"This site was generated by the **SSG in C** — Project #15.\n\n"
"## What Is This?\n\n"
"A *static site generator* reads Markdown files, applies an HTML template,\n"
"and outputs a ready-to-deploy website — entirely written in C.\n\n"
"## Features\n\n"
"- Parses **bold**, *italic*, and `inline code`\n"
"- Generates navigation automatically from all pages\n"
"- Supports code blocks, blockquotes, and both list types\n"
"- Copies CSS, JS, and image assets to the output folder\n\n"
"Visit the [About](about.html) page to learn more.\n\n"
"---\n\n"
"> Built in C. No external libraries. No frameworks.\n",f);
            fclose(f); printf("  [init] Created index.md\n");
        }
    }

    /* about.md */
    snprintf(p,MAX_PATH,"%s/about.md",input_dir);
    if (access(p,F_OK)!=0) {
        FILE *f=fopen(p,"w");
        if (f) {
            fputs(
"# About\n\n"
"This page was generated by the C Static Site Generator.\n\n"
"## How It Works\n\n"
"1. Scan the input directory for `.md` files\n"
"2. Parse each file with a custom Markdown parser\n"
"3. Inject the HTML into a template using `{{placeholder}}` substitution\n"
"4. Write `.html` files to the output directory\n\n"
"## Code Example\n\n"
"```c\n"
"// The core of the template engine\n"
"if (strstr(line, \"{{content}}\")) {\n"
"    fputs(html_content, output_file);\n"
"} else {\n"
"    fputs(line, output_file);\n"
"}\n"
"```\n\n"
"---\n\n"
"Built as Project #15 of the C Programming series.\n",f);
            fclose(f); printf("  [init] Created about.md\n");
        }
    }
}

/* ──────────────────────────────────────────
   BUILD ONE PAGE
────────────────────────────────────────── */
int build_page(const char *input_dir, const char *output_dir,
               const char *filename, const char *tmpl,
               int incremental) {
    char src[MAX_PATH], dst[MAX_PATH];
    snprintf(src,MAX_PATH,"%s/%s",input_dir,filename);
    char html_name[MAX_PATH]; change_ext(filename,html_name,".html");
    snprintf(dst,MAX_PATH,"%s/%s",output_dir,html_name);

    if (incremental&&file_mtime(dst)>file_mtime(src)) {
        printf("  [skip] %s\n",filename); return 0;
    }

    FILE *fp=fopen(src,"r"); if (!fp) return -1;
    char *md=calloc(1,MAX_CONTENT);
    size_t n=fread(md,1,MAX_CONTENT-1,fp); md[n]='\0'; fclose(fp);

    char *html=calloc(1,MAX_CONTENT*3);
    char title[256]={0};
    parse_markdown(md,html,MAX_CONTENT*3,title);
    if (!title[0]) get_slug(filename,title);

    char slug[MAX_PATH]; get_slug(filename,slug);
    char *nav=calloc(1,MAX_CONTENT);
    build_nav(nav,MAX_CONTENT,slug);

    char *out=calloc(1,MAX_CONTENT*4);
    apply_template(tmpl,html,title,slug,nav,out,MAX_CONTENT*4);

    FILE *of=fopen(dst,"w");
    if (of){fputs(out,of);fclose(of);}
    printf("  [build] %-28s → %s\n",filename,html_name);

    free(md); free(html); free(nav); free(out);
    return 1;
}

/* ──────────────────────────────────────────
   MAIN BUILD
────────────────────────────────────────── */
void build_site(const char *input_dir, const char *output_dir,
                int incremental, int clean) {
    printf("\n╔════════════════════════════════════════════════╗\n");
    printf("║   STATIC SITE GENERATOR  (C Project #15)      ║\n");
    printf("╚════════════════════════════════════════════════╝\n\n");

    ensure_dir(input_dir);
    ensure_dir(output_dir);

    if (clean) {
        char cmd[MAX_PATH*2+32];
        snprintf(cmd,sizeof(cmd),"rm -rf %s && mkdir -p %s",output_dir,output_dir);
        system(cmd);
        printf("  [clean] Output cleared.\n");
    }

    gen_defaults(input_dir);
    load_config(input_dir);
    printf("  Site : %s\n\n", cfg("site_name","My Site"));

    first_pass(input_dir);
    printf("  Pages: %d found.\n\n", page_count);

    char tmpl[MAX_PATH];
    snprintf(tmpl,MAX_PATH,"%s/template/base.html",input_dir);

    int built=0, skipped=0;
    DIR *d=opendir(input_dir); if (!d) return;
    struct dirent *e;
    while ((e=readdir(d))!=NULL) {
        const char *n=e->d_name;
        if (n[0]=='.'||!strstr(n,".md")&&!strstr(n,".txt")) continue;
        if (!strcmp(n,"site.cfg")) continue;
        int r=build_page(input_dir,output_dir,n,tmpl,incremental);
        if (r>0) built++; else if (r==0) skipped++;
    }
    closedir(d);

    copy_assets(input_dir,output_dir);

    printf("\n  Done! Built: %d  Skipped: %d  Output: %s/\n\n",
           built, skipped, output_dir);
}

/* ──────────────────────────────────────────
   MAIN
────────────────────────────────────────── */
int main(int argc, char *argv[]) {
    const char *idir="content", *odir="public";
    int clean=0, incr=0;

    for (int i=1;i<argc;i++) {
        if (!strcmp(argv[i],"--clean"))       clean=1;
        else if (!strcmp(argv[i],"--incremental")) incr=1;
        else if (!strcmp(argv[i],"--help")||!strcmp(argv[i],"-h")) {
            printf("Usage: %s [input] [output] [--clean] [--incremental]\n",argv[0]);
            printf("  Defaults: input=content/  output=public/\n"); return 0;
        }
        else if (argv[i][0]!='-') {
            if (idir==(char*)"content") idir=argv[i];
            else odir=argv[i];
        }
    }

    build_site(idir,odir,incr,clean);
    return 0;
}