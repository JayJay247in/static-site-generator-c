# Static Site Generator in C

> **C Projects Series — Project #15**  
> A fully functional static site generator built in C that converts Markdown files into a complete HTML website. Supports bold/italic/code/links/images, heading anchors, code blocks, blockquotes, ordered and unordered lists, auto-generated navigation, a `{{placeholder}}` template engine, key-value config file, CSS scaffolding, asset directory copying, and incremental builds.

---

## What This Project Covers

| Concept | Where It's Used |
|---|---|
| `opendir()` / `readdir()` | Directory traversal — scans input dir for `.md` files |
| Two-pass build | Pass 1 builds page registry; pass 2 builds HTML |
| Custom Markdown parser | `parse_inline()` + `parse_markdown()` — block + inline rules |
| Template engine | `apply_template()` — `strstr`-based `{{key}}` substitution |
| Config file parser | `site.cfg` — `key = value` with `#` comments |
| Auto-nav generation | Builds `<nav>` from page registry with active-page marking |
| `stat()` mtime | Incremental builds — skip if output is newer than input |
| Asset copying | Copies `css/`, `js/`, `img/`, `fonts/` to output directory |
| Scaffolding | Auto-generates template, CSS, and sample content on first run |
| `argc`/`argv` | `--clean`, `--incremental`, custom input/output paths |
| HTML escaping | `< > &` → `&lt; &gt; &amp;` in parsed content |
| `strftime` | Today's date formatted into every page |

---

## Supported Markdown

| Syntax | Output |
|---|---|
| `# H1` through `###### H6` | `<h1>` to `<h6>` with anchor IDs |
| `**bold**` | `<strong>bold</strong>` |
| `*italic*` | `<em>italic</em>` |
| `` `code` `` | `<code>code</code>` |
| `[text](url)` | `<a href="url">text</a>` |
| `![alt](src)` | `<img src="src" alt="alt">` |
| `---` | `<hr>` |
| ` ```lang ... ``` ` | `<pre><code class="language-lang">` |
| `> quote` | `<blockquote><p>` |
| `- item` or `* item` | `<ul><li>` |
| `1. item` | `<ol><li>` |
| Blank line | Paragraph separator |

## Template Placeholders

| `{{key}}` | Replaced With |
|---|---|
| `{{content}}` | Parsed HTML body of the page |
| `{{title}}` | First `# heading` found in the file |
| `{{site_name}}` | From `site.cfg` |
| `{{site_desc}}` | From `site.cfg` |
| `{{author}}` | From `site.cfg` |
| `{{date}}` | Today's date string |
| `{{filename}}` | Slug (base filename without extension) |
| `{{nav}}` | Auto-generated `<ul class="nav">` |

---

## Project Structure

```
static-site-generator-c/
├── ssg.c           # Full source code (~700 lines)
└── README.md       # This file

# Auto-generated on first run:
content/
  ├── site.cfg              key = value config
  ├── index.md              sample home page
  ├── about.md              sample about page
  ├── template/base.html    HTML template
  └── css/style.css         default stylesheet

public/                     output — open in browser
  ├── index.html
  ├── about.html
  └── css/style.css
```

---

## How to Compile and Run

```bash
gcc ssg.c -o ssg -Wall
./ssg                               # content/ → public/ (auto-scaffolds)
./ssg input/ output/                # custom directories
./ssg input/ output/ --clean        # wipe output directory first
./ssg input/ output/ --incremental  # skip unchanged files
./ssg --help
```

Open `public/index.html` in any browser after building.

---

## Example

`content/index.md`:
```markdown
# Welcome

This is **bold** and *italic* with `code`.

- Item one
- Item two

[Learn more](about.html)
```

Produces `public/index.html` with complete HTML, active nav, styled CSS, and correct title tag automatically.

---

## Configuration (`site.cfg`)

```
site_name = My Awesome Blog
site_desc = Posts about C programming
author    = Your Name
base_url  =
```

---

## Key Concepts Explained

### Two-Pass Build — Why It's Necessary
```
Pass 1: first_pass()    Scan all .md files → build pages[] registry
                        Extract title from first # heading in each file

Pass 2: build_page()    For each file: parse → build nav from registry
                        → apply template → write .html
```
You can't build the nav for page A without knowing page B's title. Pass 1 collects titles and filenames for all pages first. Pass 2 uses that complete registry when building each page's nav.

### Markdown Inline Parser
```c
// Scanning character-by-character:
if (c == '*' && src[si+1] == '*') {       // bold starts
    const char *end = strstr(src+si+2, "**");
    // copy inner text between ** and **
    output: <strong>inner</strong>
    si = position after closing **
}
```
The inline parser scans a line character by character. When it finds a pattern opener (`**`, `*`, `` ` ``, `[`, `![`), it uses `strstr` or `strchr` to find the closing delimiter, extracts the inner text, and wraps it in the corresponding HTML tag. Non-matching characters are copied verbatim (with HTML escaping for `< > &`).

### Template Engine
```c
while (strstr(line, "{{")) {
    char *close = strstr(line + ci + 2, "}}");
    char key[64]; strncpy(key, line+ci+2, close - (line+ci+2));
    const char *value = lookup(key);   // "content", "title", "date"...
    memcpy(output + di, value, strlen(value));
    ci = (close - line) + 2;           // skip past }}
}
```
A linear scan per line, replacing every `{{key}}` with its value. Same principle as Mustache, Handlebars, and Jinja2 — just the core mechanism without loops or conditionals.

### Config Parser
```c
char *eq = strchr(line, '=');  // find the separator
*eq = '\0';                    // split the string
char *key = line;              // left side (trimmed)
char *val = eq + 1;            // right side (trimmed)
cfg_set(key, val);
```
`key = value` format per line. Whitespace trimmed from both sides. `#` lines skipped. This is the same format as `.ini` files, `.env` files, and nginx configuration.

### Incremental Build
```c
if (file_mtime(output_html) > file_mtime(source_md)) {
    skip this file;  // output is already newer than input
}
```
`stat()` → `st_mtime` gives the last modification time. If the `.html` output was modified after the `.md` source, nothing has changed and the file is skipped. This is the core of `make`, webpack's cache, and build systems generally.

### Heading Anchor IDs
```c
// "Hello World" → "hello-world"
for each char in heading text:
    if alphanumeric: append lowercase char
    if space:        append '-'
```
Every heading gets a machine-readable ID: `<h2 id="hello-world">Hello World</h2>`. This enables `#hello-world` fragment links. The same logic is used by GitHub's Markdown renderer.

---

## Concepts Practiced (Roadmap Reference)

1. ✅ `opendir()` / `readdir()` — directory traversal
2. ✅ Two-pass build — discovery then generation
3. ✅ Custom Markdown parser — block + inline rules
4. ✅ Template engine — `{{key}}` substitution
5. ✅ Config file parser — key = value format
6. ✅ Auto-navigation from page registry
7. ✅ Heading anchor IDs from text
8. ✅ `stat()` mtime — incremental build skip
9. ✅ Asset copying — directory traversal + file copy
10. ✅ Scaffolding — generate defaults on first run
11. ✅ `argc`/`argv` — CLI flags and custom paths
12. ✅ HTML escaping — `< > &` entities
13. ✅ `strftime` — formatted date into pages
14. ✅ `fread` whole file — read source in one call

---

## What's New Compared to Project #14

| Feature | Project #14 (Filesystem) | Project #15 (SSG) |
|---|---|---|
| I/O type | Block-aligned binary | Line-by-line text |
| Parser | None | Markdown block + inline rules |
| Template | None | `{{placeholder}}` engine |
| Multi-pass | Single pass | Two-pass (discover, then build) |
| Output | Binary disk image | Valid HTML for a browser |
| New API | `fseek`, inode structs | `opendir`, `dirent`, `stat` |
| Use case | Storage layer | Developer tooling |

---

## How to Push to GitHub

```bash
mkdir ~/projects/static-site-generator-c
cd ~/projects/static-site-generator-c
cp ~/Downloads/ssg.c .
cp ~/Downloads/README.md .

echo "ssg" > .gitignore
echo "content/" >> .gitignore
echo "public/" >> .gitignore

git init
git add ssg.c README.md .gitignore
git commit -m "Initial commit: Static Site Generator in C"
git remote add origin https://github.com/yourusername/static-site-generator-c.git
git branch -M main
git push -u origin main
```

---

## Author

Built as part of a hands-on C programming learning series.  
Focus: system-level thinking, memory awareness, and real-world problem solving.