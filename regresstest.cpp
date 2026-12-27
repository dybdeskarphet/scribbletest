// Regression tests for specific bugs (numbers are those in ROADMAP.md); quick - run w/ `WriteTest --regress`.
// Files are left in <out>/regresstest; Linux/macOS only

#include "scribbletest.h"
#include "headless.h"
#include "scribbleapp.h"
#include "scribbledoc.h"
#include "scribblearea.h"
#include "document.h"
#include "page.h"
#include "element.h"
#include "selection.h"
#include "scribblemode.h"
#include "application.h"
#include "documentlist.h"
#include "mainwindow.h"
#include "scribbleconfig.h"
#include "scribblesync.h"
#include "syncundo.h"
#include "configdialog.h"
#include "pentoolbar.h"
#include "rulingdialog.h"
#include "linkdialog.h"
#include "strokebuilder.h"
#include "ugui/textedit.h"
#include "ugui/uidriver.h"
#include "usvg/svgparser.h"
#include "ulib/fileutil.h"
#include "ulib/platformutil.h"
#include "ulib/stringutil.h"

#if PLATFORM_WIN
void ScribbleTest::runRegressionTests() { resultStr = "regression tests: not supported on Windows"; }
#else

#include <fstream>
#include <sstream>
#include <signal.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

Element* testStroke(const std::string& id, Dim x = 100, Dim y = 100)
{
  Path2D path;
  path.moveTo(Point(x, y));
  path.lineTo(Point(x + 50, y + 20));
  path.lineTo(Point(x + 90, y + 5));
  SvgPath* node = new SvgPath(path);
  node->setAttr<color_t>("fill", Color::NONE);
  setSvgStrokeColor(node, Color::BLACK);
  node->setAttr<float>("stroke-width", 2.0f);
  node->setXmlId(id.c_str());
  return new Element(node);
}

int countSubstr(const std::string& s, const char* sub)
{
  int n = 0;
  for(size_t pos = s.find(sub); pos != std::string::npos; pos = s.find(sub, pos + 1))
    ++n;
  return n;
}

// wait up to ~5 s for file to appear (for processes started in background)
bool waitForFile(const std::string& path)
{
  for(int ii = 0; ii < 500; ++ii) {
    if(access(path.c_str(), F_OK) == 0)
      return true;
    usleep(10000);
  }
  return false;
}

}  // namespace

void ScribbleTest::runRegressionTests()
{
  nFailed = 0;
  int nchecks = 0;
  std::string details;
  std::string section;
  ScribbleApp* app = ScribbleApp::app;
  Timestamp t0 = mSecSinceEpoch();
  const std::string dir = outPath + "/regresstest";
  removeDir(dir);
  createPath(dir);

  auto check = [&](bool ok, const std::string& what) {
    ++nchecks;
    if(!ok) {
      ++nFailed;
      details += "regress FAIL: " + section + ": " + what + "\n";
      fprintf(stderr, "regress FAIL: %s: %s\n", section.c_str(), what.c_str());  // in case we crash later
    }
    return ok;
  };
  auto d = [&](){ return app->activeDoc(); };
  auto addStroke = [&](int pg, const std::string& id) {
    Page* page = d()->document->pages[pg];
    page->ensureLoaded();
    d()->startAction(pg);
    page->addStroke(testStroke(id, 100, 100 + 10*page->strokeCount()));
    d()->endAction();
  };
  // strokes on page pg of the document saved at path, or -1 on error
  auto diskStrokes = [&](const std::string& path, int pg) {
    Document doc;
    if(doc.load(new FileStream(path.c_str(), "rb"), false) != Document::LOAD_OK || !doc.ensurePagesLoaded())
      return -1;
    return pg < doc.numPages() ? doc.pages[pg]->strokeCount() : -1;
  };

  {
    section = "1: link opened w/o a shell";
    // fake xdg-open which records its argument
    const std::string bindir = dir + "/bin", log = dir + "/opened", pwned = dir + "/pwned";
    createPath(bindir);
    const std::string script = bindir + "/xdg-open";
    FILE* f = fopen(script.c_str(), "w");
    if(check(f != NULL, "create fake xdg-open")) {
      fprintf(f, "#!/bin/sh\nprintf '%%s' \"$1\" > '%s.tmp' && mv '%s.tmp' '%s'\n", log.c_str(), log.c_str(), log.c_str());
      fclose(f);
      chmod(script.c_str(), 0755);
      const std::string oldpath = getenv("PATH") ? getenv("PATH") : "";
      setenv("PATH", (bindir + ":" + oldpath).c_str(), 1);
      const std::string url = "http://example.com/a';touch '" + pwned + "';echo '&b=$(id)";
      ScribbleApp::openURL(url.c_str());
      check(waitForFile(log), "xdg-open not run");
      usleep(100000);
      check(access(pwned.c_str(), F_OK) != 0, "command in link was executed");
      std::string got = readFile(log.c_str());
      check(got == url, "xdg-open got: " + got);
      setenv("PATH", oldpath.c_str(), 1);
    }
  }

  {
    section = "2: copy of pages not yet loaded";
    const std::string path = dir + "/copy.svgz";
    const int npages = 8;
    d()->newDocument();
    for(int pg = 0; pg < npages; ++pg) {
      if(pg > 0)
        d()->newPage();
      addStroke(pg, fstring("copy%d", pg));
    }
    d()->saveDocument(path.c_str(), Document::SAVE_FORCE);
    check(app->openDocument(path), "open");
    int nunloaded = 0;
    for(Page* p : d()->document->pages)
      nunloaded += p->loadStatus == Page::NOT_LOADED ? 1 : 0;
    check(nunloaded > 0, "precondition: some pages not loaded");
    int prevMode = scribbleMode->getMode();
    scribbleMode->setMode(MODE_PAGESEL);
    d()->doCommand(ID_SELALL);
    d()->doCommand(ID_COPYSEL);
    std::stringstream ss;
    if(check(app->clipboard != NULL, "clipboard set"))
      app->clipboard->saveSVG(ss);
    int ncopied = countSubstr(ss.str(), "id=\"copy");
    check(ncopied == npages, fstring("%d of %d strokes copied", ncopied, npages));
    d()->doCommand(ID_SELALL);
    scribbleMode->setMode(prevMode);
  }

  {
    section = "3: edit after undoing a page property change";
    const std::string path = dir + "/props.svgz";
    d()->newDocument();
    addStroke(0, "first");
    d()->saveDocument(path.c_str(), Document::SAVE_FORCE);
    PageProperties props = d()->document->pages[0]->getProperties();
    props.color = Color(10, 20, 30);
    d()->setPageProperties(&props, false, false, false);
    check(d()->saveDocument(), "save after color change");
    d()->doCommand(ID_UNDO);
    addStroke(0, "second");
    check(d()->isModified(), "document not modified");
    check(d()->saveDocument(), "save");
    int n = diskStrokes(path, 0);
    check(n == 2, fstring("%d strokes on disk, expected 2", n));
  }

  {
    section = "4: removeDir() doesn't follow symlinks";
    const std::string trash = dir + "/trash", victim = dir + "/victim";
    createPath(trash + "/folder");
    createPath(victim);
    FILE* f = fopen((victim + "/keep.txt").c_str(), "w");
    if(check(f != NULL, "create file"))
      fclose(f);
    check(symlink(victim.c_str(), (trash + "/folder/link").c_str()) == 0, "create link");
    check(removeDir(FSPath(trash + "/"), false), "removeDir failed");
    check(access((victim + "/keep.txt").c_str(), F_OK) == 0, "file in link target deleted");
    check(access((trash + "/folder").c_str(), F_OK) != 0, "folder not removed");
  }

  {
    section = "5: undo delete doesn't overwrite";
    const std::string docs = dir + "/docs/", trash = dir + "/undotrash/";
    createPath(docs);
    auto put = [&](const std::string& name, const char* text) {
      FILE* f = fopen((docs + name).c_str(), "w");
      if(f) { fputs(text, f); fclose(f); }
    };
    put("a.svg", "old");
    std::unique_ptr<DocumentList> list(new DocumentList(docs.c_str(), trash.c_str()));
    list->currDir = FSPath(docs);
    list->contextMenuItem = FSPath(docs + "a.svg");
    list->deleteItem();
    check(access((docs + "a.svg").c_str(), F_OK) != 0, "not deleted");
    put("a.svg", "new");
    list->undoDelete();
    check(readFile((docs + "a.svg").c_str()) == "new", "newer file overwritten");
    bool restored = false;
    for(const std::string& f : lsDirectory(FSPath(docs)))
      restored = restored || readFile((docs + f).c_str()) == "old";
    check(restored, "deleted file not restored");
  }

  {
    section = "6: Esc on save conflict keeps edits";
    const std::string path = dir + "/conflict.svgz";
    d()->newDocument();
    addStroke(0, "base");
    d()->saveDocument(path.c_str(), Document::SAVE_FORCE);
    check(app->openDocument(path), "open");
    addStroke(0, "mine");
    // modification by another app
    FILE* f = fopen(path.c_str(), "ab");
    if(f) { fputc(0, f); fclose(f); }
    UiDriver ui(ScribbleApp::gui);
    Application::uiDriver = &ui;
    std::vector<std::string> seen;
    for(int ii = 0; ii < 3; ++ii) {
      ui.onModal("", [&](UiDriver& u, Window* w){
        seen.push_back(UiDriver::widgetText(w));
        if(app->documentList && w == app->documentList)
          app->documentList->finish(DocumentList::REJECTED);
        else
          u.key(SDLK_ESCAPE);
      });
    }
    app->doSave(d());
    ui.clearModalHandlers();
    Application::uiDriver = NULL;
    check(!seen.empty() && seen[0].find("Save conflict") != std::string::npos, "no conflict dialog");
    int n = d()->document->pages[0]->strokeCount();
    check(n == 2, fstring("%d strokes in document after Esc, expected 2", n));
    d()->document->pages[0]->dirtyCount = 0;  // don't prompt when closing
    d()->newDocument();
  }

  {
    section = "6: Esc on damaged document doesn't keep editing the damaged file";
    const std::string path = dir + "/damaged.html", page1 = dir + "/damaged_page001.svg";
    d()->newDocument();
    addStroke(0, "base");
    d()->saveDocument(path.c_str(), Document::SAVE_FORCE | Document::SAVE_MULTIFILE);
    d()->newDocument();
    // empty index file w/ page files present is loaded as a damaged document
    FILE* f = fopen(path.c_str(), "w");
    if(f) fclose(f);
    const std::string pagedata = readFile(page1.c_str());
    check(!pagedata.empty(), "precondition: page file");
    UiDriver ui(ScribbleApp::gui);
    Application::uiDriver = &ui;
    std::vector<std::string> seen;
    for(int ii = 0; ii < 3; ++ii) {
      ui.onModal("", [&](UiDriver& u, Window* w){
        seen.push_back(UiDriver::widgetText(w));
        if(app->documentList && w == app->documentList)
          app->documentList->finish(DocumentList::REJECTED);
        else
          u.key(SDLK_ESCAPE);
      });
    }
    check(app->openDocument(path), "open");
    ui.clearModalHandlers();
    Application::uiDriver = NULL;
    check(!seen.empty() && seen[0].find("Damaged document") != std::string::npos, "no damaged document dialog");
    check(!d()->fileName()[0], "still bound to damaged file");
    addStroke(0, "mine");
    app->doSave(d());
    check(readFile(page1.c_str()) == pagedata && readFile(path.c_str()).empty(), "damaged document overwritten");
    d()->document->pages[0]->dirtyCount = 0;
    d()->newDocument();
  }

  {
    section = "7: config which fails to parse is backed up";
    const std::string path = dir + "/broken.xml";
    const std::string broken = "<map><int name='autoSaveInterval' value='5'></map>";
    FILE* f = fopen(path.c_str(), "w");
    if(f) { fputs(broken.c_str(), f); fclose(f); }
    ScribbleConfig config;
    check(!config.loadConfigFile(path.c_str()), "loaded broken file");
    check(readFile((path + ".bad").c_str()) == broken, "no backup copy");
    ScribbleConfig missing;
    missing.loadConfigFile((dir + "/nothere.xml").c_str());
    check(access((dir + "/nothere.xml.bad").c_str(), F_OK) != 0, "backup of missing file");
    // a truncated (empty) file must not replace the backup of an earlier damaged one
    FILE* g = fopen(path.c_str(), "w");
    if(g) fclose(g);
    ScribbleConfig emptied;
    emptied.loadConfigFile(path.c_str());
    check(readFile((path + ".bad").c_str()) == broken, "backup replaced by empty file");
  }

  {
    section = "8: failed config save keeps old file";
    const std::string path = dir + "/atomic.xml";
    ScribbleConfig config;
    config.set("autoSaveInterval", 90);
    check(config.saveConfigFile(path.c_str()), "save");
    const std::string before = readFile(path.c_str());
    // make writes beyond 64 bytes fail
    struct rlimit oldlim, lim;
    getrlimit(RLIMIT_FSIZE, &oldlim);
    lim = oldlim;
    lim.rlim_cur = 64;
    auto oldsig = signal(SIGXFSZ, SIG_IGN);
    setrlimit(RLIMIT_FSIZE, &lim);
    bool saved = config.saveConfigFile(path.c_str());
    bool exported = config.exportFile(path.c_str());
    setrlimit(RLIMIT_FSIZE, &oldlim);
    signal(SIGXFSZ, oldsig);
    check(!saved && !exported, "failure not reported");
    check(readFile(path.c_str()) == before, "old file damaged");
  }

  {
    section = "9: cancelled save-as after load error doesn't unprotect original";
    const std::string path = dir + "/damaged.svgz";
    d()->newDocument();
    for(int pg = 0; pg < 3; ++pg) {
      if(pg > 0)
        d()->newPage();
      for(int ii = 0; ii < 40; ++ii)
        addStroke(pg, fstring("dmg%d_%d", pg, ii));
    }
    d()->activeArea->gotoPos(0, Point(0, 0));
    d()->saveDocument(path.c_str(), Document::SAVE_FORCE);
    // damage a page which isn't loaded when document is opened: blocks are SVG header, pages, then footer
    check(d()->document->blockInfo.size() > 4, "precondition: block index");
    const size_t start = d()->document->blockInfo[3].offset, end = d()->document->blockInfo[4].offset;
    d()->newDocument();
    std::string data = readFile(path.c_str());
    for(size_t ii = start; ii < end && ii < data.size(); ++ii)
      data[ii] = char(0xFF);
    FILE* f = fopen(path.c_str(), "wb");
    if(f) { fwrite(data.data(), 1, data.size(), f); fclose(f); }
    check(diskStrokes(path, 0) < 0, "precondition: damage detected by full load");
    UiDriver ui(ScribbleApp::gui);
    Application::uiDriver = &ui;
    for(int ii = 0; ii < 6; ++ii) {
      ui.onModal("", [&](UiDriver& u, Window* w){
        if(app->documentList && w == app->documentList)
          app->documentList->finish(DocumentList::REJECTED);
        else
          u.key(SDLK_ESCAPE);
      });
    }
    check(app->openDocument(path), "open");
    int nbad = 0;
    for(Page* p : d()->document->pages)
      nbad += p->loadStatus == Page::LOAD_SVG_ERROR ? 1 : 0;
    check(nbad == 0, "precondition: damage not yet noticed");
    addStroke(d()->activeArea->currPageNum, "mine");
    app->saveDocument();  // fails, "save as" cancelled
    app->doSave(d());
    ui.clearModalHandlers();
    Application::uiDriver = NULL;
    check(readFile(path.c_str()) == data, "original overwritten");
    for(Page* p : d()->document->pages)
      p->dirtyCount = 0;
    d()->newDocument();
  }

  {
    section = "10: damaged page file of multi-file document";
    const std::string path = dir + "/multi.html", page2 = dir + "/multi_page002.svg";
    auto make = [&]() {
      d()->newDocument();
      for(int pg = 0; pg < 3; ++pg) {
        if(pg > 0)
          d()->newPage();
        for(int ii = 0; ii < 5; ++ii)
          addStroke(pg, fstring("multi%d_%d", pg, ii));
      }
      d()->activeArea->gotoPos(0, Point(0, 0));
      d()->saveDocument(path.c_str(), Document::SAVE_FORCE | Document::SAVE_MULTIFILE);
      d()->newDocument();
      std::string data = readFile(page2.c_str());
      data.resize(data.size()/2);
      FILE* f = fopen(page2.c_str(), "wb");
      if(f) { fwrite(data.data(), 1, data.size(), f); fclose(f); }
      removeFile(page2 + ".bad");
      return data;
    };

    std::string damaged = make();
    check(d()->openDocument(path.c_str()) == Document::LOAD_OK, "open");
    d()->deletePage(0);
    d()->saveDocument();
    check(readFile(page2.c_str()) == damaged || readFile((page2 + ".bad").c_str()) == damaged,
        "damaged page file lost");

    make();
    check(d()->openDocument(path.c_str()) == Document::LOAD_OK, "open");
    d()->newPage(1);
    check(d()->document->numPages() == 4, fstring("%d pages after insert", d()->document->numPages()));
    d()->doCommand(ID_UNDO);
    check(d()->document->numPages() == 3, fstring("%d pages after undo", d()->document->numPages()));
    for(Page* p : d()->document->pages)
      p->dirtyCount = 0;
    d()->newDocument();
  }

  {
    section = "11: .svg.gz document";
    const std::string path = dir + "/comp.svg.gz";
    d()->newDocument();
    addStroke(0, "gz");
    check(d()->saveDocument(path.c_str(), Document::SAVE_FORCE), "save");
    check(diskStrokes(path, 0) == 1, "can't read back");
  }

  {
    section = "12: free eraser keeps other content of links";
    Path2D path;
    path.moveTo(Point(10, 10));
    path.lineTo(Point(200, 10));
    SvgPath* stroke = new SvgPath(path);
    stroke->addClass(Element::STROKE_PEN_CLASS);
    stroke->setAttr<color_t>("fill", Color::NONE);
    setSvgStrokeColor(stroke, Color::BLACK);
    stroke->setAttr<float>("stroke-width", 2.0f);
    Image img(20, 20);
    img.fill(Color::RED);
    SvgImage* image = new SvgImage(std::move(img), Rect::ltwh(90, 40, 40, 40));
    // shape the eraser can't split
    SvgPath* shape = new SvgPath(Path2D().addRect(Rect::ltwh(20, 40, 30, 30)));
    SvgG* group = new SvgG();
    group->addClass("hyperref");
    Element* link = new Element(group);
    link->addChild(new Element(stroke));
    link->addChild(new Element(image));
    link->addChild(new Element(shape));
    check(link->freeErase(Point(100, 0), Point(100, 20), 8), "stroke not erased");
    std::vector<Element*> pieces = link->getEraseSubPaths();
    int nimages = 0, npaths = 0;
    if(check(pieces.size() == 1, "no result")) {
      for(SvgNode* n : pieces[0]->containerNode()->children()) {
        nimages += n->type() == SvgNode::IMAGE ? 1 : 0;
        npaths += n->type() == SvgNode::PATH ? 1 : 0;
      }
    }
    check(nimages == 1, "image dropped from link");
    check(npaths == 3, fstring("%d paths, expected 2 pieces of stroke and the shape", npaths));
    for(Element* e : pieces)
      e->deleteNode();
    link->deleteNode();
  }

#if PLATFORM_LINUX
  {
    section = "13: SIGTERM saves before quitting";
    const std::string path = dir + "/sigterm.svgz";
    d()->newDocument();
    addStroke(0, "saved");
    d()->saveDocument(path.c_str(), Document::SAVE_FORCE);
    addStroke(0, "unsaved");
    struct sigaction act = {};
    sigaction(SIGTERM, NULL, &act);
    if(check(act.sa_handler != SIG_DFL, "no handler for SIGTERM")) {
      raise(SIGTERM);
      Timestamp start = mSecSinceEpoch();
      while(Application::runApplication && mSecSinceEpoch() - start < 5000) {
        Application::processEvents();
        usleep(1000);
      }
      check(!Application::runApplication, "application not asked to quit");
      int n = diskStrokes(path, 0);
      check(n == 2, fstring("%d strokes on disk, expected 2", n));
      Application::runApplication = true;  // for remaining tests
    }
  }
#endif

  {
    section = "14: rounding zoom below last page";
    d()->newDocument();
    ScribbleArea* area = d()->activeArea;
    area->roundZoom(100, 1E5);  // crashes if not handled
    area->roundZoom(100, -1E5);
    check(area->currPageNum >= 0 && area->currPageNum < d()->document->numPages(), "page number");
  }

  {
    section = "15: clearing document config";
    d()->newDocument();
    d()->resetDocPrefs();
    // views must use new config - ASan reports use of the deleted one
    ie(200, 200, 1, pen, press);
    ie(240, 220, 1, pen);
    ie(0, 0, 0, pen, release);
    check(d()->document->pages[0]->strokeCount() == 1, "no stroke");
    d()->document->pages[0]->dirtyCount = 0;
  }

  {
    section = "16: recursive external references";
    auto put = [&](const std::string& name, const std::string& body) {
      FILE* f = fopen((dir + "/" + name).c_str(), "w");
      if(f) {
        fputs(("<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'>" + body
            + "</svg>").c_str(), f);
        fclose(f);
      }
    };
    put("self.svg", "<use xlink:href='self.svg#x'/><use xlink:href='./self.svg'/><image xlink:href='self.svg'/>");
    put("one.svg", "<use xlink:href='two.svg'/><use xlink:href='two.svg'/>");
    put("two.svg", "<use xlink:href='one.svg'/><use xlink:href='one.svg'/>");
    for(const char* name : {"self.svg", "one.svg"}) {
      SvgParser parser;
      std::unique_ptr<SvgDocument> doc(parser.parseFile((dir + "/" + name).c_str()));
      check(doc != NULL, fstring("%s not parsed", name));
    }
    put("leaf.svg", "<rect width='5' height='5'/>");
    put("top.svg", "<use xlink:href='leaf.svg'/>");
    SvgParser parser;
    std::unique_ptr<SvgDocument> doc(parser.parseFile((dir + "/top.svg").c_str()));
    check(doc && doc->bounds().width() > 4, "ordinary external reference not loaded");
  }

  {
    section = "17: bad .svgz block index";
    const std::string path = dir + "/index.svgz";
    d()->newDocument();
    addStroke(0, "a");
    d()->newPage();
    addStroke(1, "b");
    d()->saveDocument(path.c_str(), Document::SAVE_FORCE);
    d()->newDocument();
    const std::string good = readFile(path.c_str());
    // index: 2 byte length at offset 14, then 16 byte entries: offset, crc, length, 0
    auto withIndex = [&](int nbytes, int badentry) {
      std::string data = good;
      data[14] = char(nbytes & 0xFF);
      data[15] = char(nbytes >> 8);
      if(badentry >= 0)
        memset(&data[16 + 16*badentry], 0xFF, 4);  // offset
      FILE* f = fopen(path.c_str(), "wb");
      if(f) { fwrite(data.data(), 1, data.size(), f); fclose(f); }
    };
    const int nentries = (uint8_t(good[14]) | (uint8_t(good[15]) << 8))/16;
    check(nentries == 5, fstring("precondition: %d index entries", nentries));
    struct { const char* name; int nbytes; int badentry; } cases[] = {
      {"one entry", 16, -1}, {"partial entry", 17, -1}, {"fewer entries than pages", 48, -1},
      {"offset out of order", 80, 1}, {"offset past end", 80, 4}
    };
    for(const auto& c : cases) {
      withIndex(c.nbytes, c.badentry);
      Image thumb = ScribbleDoc::extractThumbnail(path.c_str());
      // whole file can still be decompressed, so both pages should load
      check(diskStrokes(path, 1) == 1, fstring("%s: page not loaded", c.name));
    }
  }

  {
    section = "18: malformed elements";
    {  // <a> which isn't a direct child of link
      SvgG* group = new SvgG();
      group->addClass("hyperref");
      SvgG* inner = new SvgG();
      inner->addChild(new SvgG(SvgNode::A));
      group->addChild(inner);
      Element* e = new Element(group);
      check(e->containerNode()->children().size() == 1, "content changed");
      e->deleteNode();
    }
    {  // link saved and reloaded; link group w/o <a>
      const std::string path = dir + "/link.svg";
      FILE* f = fopen(path.c_str(), "w");
      if(f) {
        fputs("<svg id='write-document' xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink'>"
            "<svg class='write-page' width='400' height='400'><g class='write-content write-v3'>"
            "<g class='hyperref'><path d='M10 10 L20 20'/><a xlink:href='http://example.com/x'></a></g>"
            "<g class='hyperref'><path d='M30 30 L40 40'/></g>"
            "</g></svg></svg>", f);
        fclose(f);
      }
      check(d()->openDocument(path.c_str()) == Document::LOAD_OK, "open");
      const std::string out = dir + "/link2.svg";
      check(d()->saveDocument(out.c_str(), Document::SAVE_FORCE), "save");
      check(countSubstr(readFile(out.c_str()), "http://example.com/x") == 1, "link lost");
    }
    for(int npts : {0, 2, 9}) {  // chisel pen path w/ unexpected length
      Path2D path;
      for(int ii = 0; ii < npts; ++ii) {
        if(ii == 0) path.moveTo(Point(10, 10)); else path.lineTo(Point(10 + ii, 10 + (ii % 2)));
      }
      SvgPath* node = new SvgPath(path);
      node->addClass(Element::CHISEL_PEN_CLASS);
      Element* e = new Element(node);
      e->freeErase(Point(10, 0), Point(10, 20), 8);
      e->deleteNode();
    }
    {  // free eraser over an image which can't be decoded: PNG header for 10x10 image w/ junk pixel data
      const unsigned char header[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R',
          0, 0, 0, 10, 0, 0, 0, 10, 8, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 'I', 'D', 'A', 'T', 0xFF, 0xFF, 0, 0, 0, 0};
      Image image = Image::decodeBuffer(header, sizeof(header));
      check(image.width == 10 && !image.isNull(), "precondition: header accepted");
      const bool eraseImages = Element::ERASE_IMAGES;
      Element::ERASE_IMAGES = true;
      Element* e = new Element(new SvgImage(std::move(image), Rect::wh(50, 50)));
      check(!e->freeErase(Point(0, 0), Point(50, 50), 8), "undecodable image changed");
      e->deleteNode();
      Element::ERASE_IMAGES = eraseImages;
    }
    check(true, "no crash");
  }

  {
    // ScribbleSync driven directly, w/o a server
    auto setup = [&](ScribbleSync& sync) {
      sync.history = d()->history;
      sync.cfg = d()->cfg;
      sync.userMessage = [](std::string, int){};
      sync.syncUser = "me";
      sync.syncState = ScribbleSync::SYNC_CONNECTING;
      sync.syncDoc = false;
      sync.deletePlaceholderPage = false;
      sync.connectUUID = 77;
      sync.recvBuff.reserve(1 << 16);
    };
    auto feed = [&](ScribbleSync& sync, const std::string& data) {
      sync.recvBuff.seek(0);
      sync.recvBuff.buffsize = 0;
      sync.recvBuff.write(data.data(), data.size());
      sync.recvBuff.seek(0);
      sync.processRecvBuff();
    };

    {
      section = "20: server message w/o uuid isn't our echo";
      d()->newDocument();
      addStroke(0, "offline");  // not yet sent, so its undo header has uuid 0
      ScribbleSync sync(d());
      setup(sync);
      feed(sync, "<undo><connect name='me' uuid='77'/></undo>\n");
      check(sync.clientList.size() == 1, "connect message ignored");
      check(sync.rcvdPos == 0, "unsent edit marked as received");
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    {
      section = "21: user name w/ special characters";
      d()->newDocument();
      ScribbleSync sync(d());
      setup(sync);
      sync.syncUser = "O'Brien <&>";
      addStroke(0, "s");
      int sv[2];
      if(check(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair")) {
        const int compress = d()->cfg->Int("syncCompress", 0);
        d()->cfg->set("syncCompress", 0);
        sync.socket = sv[0];
        sync.syncState = ScribbleSync::SYNC_CONNECTED;
        sync.sendHist(true);
        char buff[4096];
        const ssize_t n = read(sv[1], buff, sizeof(buff));
        pugi::xml_document xml;
        check(n > 0 && xml.load_buffer(buff, n), "message can't be parsed");
        check(sync.syncUser == xml.child("undo").attribute("user").value(), "user name changed");
        d()->cfg->set("syncCompress", compress);
        sync.socket = -1;
        close(sv[0]);
        close(sv[1]);
      }
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    {
      section = "22: invalid data before gzip header";
      d()->newDocument();
      ScribbleSync sync(d());
      setup(sync);
      alarm(20);  // hangs if not handled
      feed(sync, std::string("x\x1F\x8B") + std::string(40, 'y'));
      feed(sync, std::string("\x1F\x8B") + std::string(60, 'y'));  // invalid gzip data
      feed(sync, "<undo><connect name='other' uuid='1'/></undo>\n");
      alarm(0);
      check(sync.clientList.size() == 1, "later data not processed");
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    {
      section = "23: invalid XML from server";
      d()->newDocument();
      addStroke(0, "s");
      ScribbleSync sync(d());
      setup(sync);
      sync.strokemap[7] = static_cast<Element*>(d()->document->pages[0]->contentNode->children().front()->ext());
      const int npages = d()->document->numPages();
      feed(sync, "<undo uuid='5' user='x'><addpage pagenum='0'/></undo>\n");
      feed(sync, "<undo uuid='6' user='x'><addpage pagenum='0'><junk/></addpage></undo>\n");
      feed(sync, "<undo uuid='7' user='x'><transform strokeuuid='7' matrix='1' internalscale=''/></undo>\n");
      check(d()->document->numPages() == npages, "page added from invalid data");
      feed(sync, "<undo uuid='8' user='x'><addpage pagenum='-5'><svg width='10' height='10'/></addpage></undo>\n");
      check(d()->document->numPages() == npages + 1, "page w/ bad page number");
      sync.strokemap.clear();
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    // ids of strokes on all pages, e.g. "a|b,c"
    auto pageStrokes = [&]() {
      std::string s;
      for(Page* p : d()->document->pages) {
        if(!s.empty())
          s += "|";
        for(SvgNode* n : p->contentNode->children())
          s += std::string(n->xmlId()) + ",";
      }
      return s;
    };
    const std::string page = "<svg width='400' height='400'><g class='write-content write-v3'>"
        "<path id='theirs' d='M10 10 L20 20'/></g></svg>";
    auto elementAt = [&](int pg, int n) {
      auto ii = d()->document->pages[pg]->contentNode->children().begin();
      std::advance(ii, n);
      return static_cast<Element*>((*ii)->ext());
    };

    {
      section = "31: unsent data dropped on reconnect";
      d()->newDocument();
      ScribbleSync sync(d());
      setup(sync);
      int sv[2];
      if(check(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair")) {
        sync.socket = sv[0];
        sync.pendingWrite.reset(new MemStream(16));
        *sync.pendingWrite << "half a message";
        sync.onConnected();
        check(!sync.pendingWrite, "data from old connection kept");
        sync.socket = -1;
        close(sv[0]);
        close(sv[1]);
      }
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    {
      section = "33: initial upload is not repeated after reconnect";
      // returns data sent by client
      auto connect = [&](bool alreadyUploaded) {
        d()->newDocument();
        addStroke(0, "s");
        ScribbleSync sync(d());
        setup(sync);
        sync.syncDoc = true;
        std::string sent;
        int sv[2];
        if(check(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair")) {
          const int compress = d()->cfg->Int("syncCompress", 0);
          d()->cfg->set("syncCompress", 0);
          sync.socket = sv[0];
          sync.onConnected();
          const std::string hist = alreadyUploaded ? "<undo uuid='1' user='me'></undo>\n" : "";
          feed(sync, hist + "<undo><connect name='me' uuid='" + std::to_string(sync.connectUUID) + "'/></undo>\n");
          check(sync.syncState == ScribbleSync::SYNC_CONNECTED, "not connected");
          char buff[4096];
          const ssize_t n = recv(sv[1], buff, sizeof(buff), MSG_DONTWAIT);
          sent.assign(buff, n > 0 ? size_t(n) : 0);
          d()->cfg->set("syncCompress", compress);
          sync.socket = -1;
          close(sv[0]);
          close(sv[1]);
        }
        sync.strokemap.clear();
        sync.syncState = ScribbleSync::SYNC_OFF;
        return sent;
      };
      const std::string first = connect(false);
      check(first.find("<undo uuid='1'") != std::string::npos, "not uploaded: " + first);
      const std::string again = connect(true);
      check(again.find("<undo uuid='1'") == std::string::npos, "uploaded again: " + again);
    }

    {
      section = "24: undo of page add after remote page add";
      d()->newDocument();
      addStroke(0, "base");
      ScribbleSync sync(d());
      setup(sync);
      sync.rcvdPos = sync.sentPos = d()->history->histPos();
      d()->newPage();
      addStroke(1, "mine");
      sync.sentPos = sync.rcvdPos = d()->history->histPos();  // server has our page
      feed(sync, "<undo uuid='50' user='x'><addpage pagenum='0'>" + page + "</addpage></undo>\n");
      check(pageStrokes() == "theirs,|base,|mine,", "after remote add: " + pageStrokes());
      d()->doCommand(ID_UNDO);  // stroke
      d()->doCommand(ID_UNDO);  // page
      check(pageStrokes() == "theirs,|base,", "after undo: " + pageStrokes());
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    {
      section = "24b: two clients each delete one of two pages";
      d()->newDocument();
      addStroke(0, "a");
      d()->newPage();
      addStroke(1, "b");
      ScribbleSync sync(d());
      setup(sync);
      sync.rcvdPos = sync.sentPos = d()->history->histPos();
      d()->deletePage(1);  // ours, not yet echoed by server
      feed(sync, "<undo uuid='51' user='x'><delpage pagenum='0'/></undo>\n");
      check(d()->document->numPages() >= 1, "document has no pages");
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    {
      section = "25: remote delete of stroke after one we deleted";
      d()->newDocument();
      addStroke(0, "s");
      addStroke(0, "x");
      addStroke(0, "y");
      ScribbleSync sync(d());
      setup(sync);
      sync.strokemap[7] = elementAt(0, 1);  // x
      sync.rcvdPos = sync.sentPos = d()->history->histPos();
      d()->startAction(0);
      d()->document->pages[0]->removeStroke(elementAt(0, 0));  // undo must reinsert s before x
      d()->endAction();
      sync.sentPos = sync.rcvdPos = d()->history->histPos();
      feed(sync, "<undo uuid='52' user='x'><delstroke strokeuuid='7'/></undo>\n");
      d()->doCommand(ID_UNDO);  // ASan reports use of deleted stroke
      check(pageStrokes() == "s,y,", "strokes: " + pageStrokes());
      sync.strokemap.clear();
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    {
      section = "26: own connect message activates sync";
      d()->newDocument();
      ScribbleSync sync(d());
      setup(sync);
      feed(sync, "<undo><connect name='me' uuid='77'/></undo>\n");
      check(sync.syncState == ScribbleSync::SYNC_CONNECTED, "still connecting");
      sync.syncState = ScribbleSync::SYNC_OFF;
    }

    {
      section = "27: history replayed before unsent edits";
      d()->newDocument();
      ScribbleSync sync(d());
      setup(sync);
      sync.syncState = ScribbleSync::SYNC_CONNECTING;
      addStroke(0, "mine");  // made while disconnected
      feed(sync, "<undo uuid='53' user='x'><addstroke strokeuuid='9' pagenum='0'>"
          "<path id='theirs' d='M10 10 L20 20'/></addstroke></undo>\n");
      check(pageStrokes() == "theirs,mine,", "order: " + pageStrokes());
      sync.strokemap.clear();
      sync.syncState = ScribbleSync::SYNC_OFF;
    }
    d()->newDocument();
  }

  {
    section = "28: whiteboard title used as file name";
    const std::string name = ScribbleApp::safeFileName("../../etc/x\\y: a/b");
    check(name.find_first_of("/\\:") == std::string::npos && name[0] != '.', "got " + name);
    check(ScribbleApp::safeFileName("Math 3.4 notes") == "Math 3.4 notes", "ordinary title changed");
    check(ScribbleApp::safeFileName("..") == "", "got " + ScribbleApp::safeFileName(".."));
  }

  {
    ScribbleApp* app = ScribbleApp::app;
    ScribbleConfig* cfg = ScribbleApp::cfg;
    // restore settings afterwards
    pugi::xml_document saved;
    cfg->saveConfig(saved.append_child("map"));
    auto restore = [&]() {
      cfg->pens.clear();
      cfg->schemeDefs.clear();
      cfg->init();
      cfg->loadConfig(saved.child("map"));
      app->loadConfig();
    };
    // process events, e.g. to delete closed dialogs, and lay out new ones so they can be clicked
    auto pump = [](){ Application::processEvents(); Application::layoutAndDraw(); };
    auto openPrefs = [&]() {
      ConfigDialog* dialog = new ConfigDialog(cfg);
      ScribbleApp::asyncDialog(dialog);
      return dialog;
    };

    {
      section = "35: reset preferences";
      cfg->set("growDown", 0);
      cfg->set("pageWidth", 123.0f);
      openPrefs()->resetPrefs();
      pump();
      check(cfg->Bool("growDown"), "setting not reset");
      check(cfg->Float("pageWidth") > 0 && cfg->Float("pageWidth") != 123, "page width "
          + std::to_string(cfg->Float("pageWidth")));
      restore();
    }

    {
      section = "36: turning off autosave";
      cfg->set("autoSaveInterval", 60);
      app->loadConfig();
      check(app->autoSaveTimer != NULL, "no timer");
      cfg->set("autoSaveInterval", 0);
      app->loadConfig();
      check(app->autoSaveTimer == NULL, "timer still running");
      restore();
    }

    {
      section = "37: imported bookmark color and tool modes";
      const std::string path = dir + "settings.xml";
      const Color prev = app->bookmarkColor;
      std::ofstream(PLATFORM_STR(path.c_str()))
          << "<map><int name='bookmarkColor' value='" << int(Color(Color::GREEN).argb()) << "'/></map>";
      check(app->loadSettings(path), "import failed");
      check(app->bookmarkColor.argb() == Color(Color::GREEN).argb(), "bookmark color not applied");
      app->bookmarkColor = prev;
      restore();
    }

    {
      section = "38: setting a value by key, then OK";
      cfg->set("growDown", 1);
      ConfigDialog* dialog = openPrefs();
      check(dialog->setValue("growDown", "0"), "key rejected");
      dialog->accept();
      dialog->finish(Dialog::ACCEPTED);
      pump();
      check(!cfg->Bool("growDown"), "value reverted by OK");
      restore();
    }

    {
      section = "40: color scheme and highlighter";
      const ScribblePen prev = app->penToolbar->pen;
      app->penToolbar->setPen(ScribblePen(Color(255, 255, 0, 127), 30,
          ScribblePen::TIP_CHISEL | ScribblePen::DRAW_UNDER), PenToolbar::PEN_MODE);
      app->penToolbar->setSchemeColors({Color(Color::BLACK)});
      check(app->penToolbar->pen.color.argb() == Color(255, 255, 0, 127).argb(), "highlighter recolored");
      app->penToolbar->setPen(prev, PenToolbar::PEN_MODE);
      restore();
      app->penToolbar->reloadSaved();
    }

    {
      section = "40b: rule color of new document";
      check(ScribbleApp::newDocRuleColor(5).color == RulingDialog::predefRulings[5][3], "preset color");
      cfg->set("ruleColor", int(Color(Color::RED).argb()));
      check(ScribbleApp::newDocRuleColor(5).argb() == Color(Color::RED).argb(), "configured color ignored");
      restore();
    }

    {
      section = "saved settings";
      const std::string store = app->savedSettingsDir();
      const std::string night = dir + "night.xml", day = dir + "day.xml";
      std::ofstream(PLATFORM_STR(night.c_str())) << "<map><int name='pageColor' value='#202124'/>"
          "<int name='ruleColor' value='#608090B0'/><pen color='#F0F0F0' width='2'/></map>";
      std::ofstream(PLATFORM_STR(day.c_str())) << "<map>"
          "<scheme name='Day' paper='#FBF1C7' rule='#BDAE93' pens='#11110F,#C14A4A'/></map>";
      check(ScribbleConfig::addSavedSettings(store, night, "regress night")
          && ScribbleConfig::addSavedSettings(store, day, "regress day"), "save");
      const Color nightPaper(0x20, 0x21, 0x24), dayPaper(0xFB, 0xF1, 0xC7);
      const ScribblePen prevPen = *app->getPen();
      d()->newDocument();

      UiDriver ui(ScribbleApp::gui);
      Application::uiDriver = &ui;
      auto apply = [&](const char* name) {
        app->showSavedSettings();
        pump();
        ui.click(std::string("button:") + name);
        pump();
      };
      auto paper = [&](){ return d()->getCurrPageColor(); };

      // a blank document gets the new page color w/o asking
      apply("regress night");
      check(paper() == nightPaper, "page color not applied to blank document");
      check(app->getPen()->color == Color(0xF0, 0xF0, 0xF0), "pen not applied");
      check(Color::fromRgb(cfg->Int("pageColor")) == nightPaper, "global default not set");
      // otherwise, ask
      addStroke(0, "x");
      ui.onModal("Apply Settings", [](UiDriver& u, Window*){ u.click("button:No"); });
      apply("regress day");
      check(paper() == nightPaper, "page color changed despite No");
      check(Color::fromRgb(cfg->Int("pageColor")) == dayPaper, "global default not updated");
      check(app->getPen()->color == Color(0x11, 0x11, 0x0F), "pen color of scheme not applied");
      check(cfg->getPen(0) && cfg->getPen(0)->color == Color(0x11, 0x11, 0x0F), "startup pen not recolored");
      ui.onModal("Apply Settings", [](UiDriver& u, Window*){ u.click("button:Yes"); });
      apply("regress day");
      check(paper() == dayPaper, "page color not changed");
      check(d()->document->pages[0]->strokeCount() == 1, "stroke lost");
      d()->doCommand(ID_UNDO);
      check(paper() == nightPaper, "undo didn't restore page color");
      check(ui.pendingModalHandlers() == 0, "expected question not asked");

      // delete
      app->showSavedSettings();
      pump();
      Widget* entry = ui.find("button:regress night");
      if(check(entry != NULL, "entry not listed")) {
        ui.onModal("Delete Saved Settings", [](UiDriver& u, Window*){ u.click("button:Delete"); });
        ui.click(ui.find("button:Delete", entry->parent()));
        pump();
        check(!ui.find("button:regress night"), "deleted entry still shown");
      }
      ui.click("button:Close");
      pump();
      int ndeleted = 0, nkept = 0;
      for(const auto& s : ScribbleConfig::savedSettings(store)) {
        ndeleted += s.name == "regress night";
        nkept += s.name == "regress day";
      }
      check(ndeleted == 0 && nkept == 1, "wrong files after delete");

      // naming
      ui.onModal("Name Saved Settings", [](UiDriver& u, Window*){
        u.type(".textbox", "regress named");
        u.click("button:OK");
      });
      std::string name = execSettingsNameDialog("day", ScribbleConfig::savedSettings(store));
      check(name == "regress named", "got '" + name + "'");
      ui.onModal("Name Saved Settings", [](UiDriver& u, Window*){ u.click("button:Cancel"); });
      check(execSettingsNameDialog("day", {}).empty(), "cancel returned a name");
      check(ui.errors.empty(), "UI driver: " + joinStr(ui.errors, "; "));
      ui.clearModalHandlers();
      Application::uiDriver = NULL;

      for(const auto& s : ScribbleConfig::savedSettings(store)) {
        if(s.name.compare(0, 8, "regress ") == 0)
          removeFile(s.path);
      }
      d()->document->pages[0]->dirtyCount = 0;
      d()->newDocument();
      restore();
      app->penToolbar->reloadSaved();
      app->setPen(prevPen);
    }

    {
      section = "41: exported settings omit platform defaults";
      const std::string path = dir + "export.xml";
      cfg->set("drawCursor", 0);
      check(cfg->exportFile(path.c_str()), "export failed");
      pugi::xml_document doc;
      doc.load_file(PLATFORM_STR(path.c_str()));
      check(!doc.child("map").find_child_by_attribute("name", "toolBars2"), "platform default exported");
      check(doc.child("map").find_child_by_attribute("name", "drawCursor"), "changed setting not exported");
      restore();
    }
  }

  {
    section = "34: moving a folder to another filesystem";
    char tmpl[] = "/dev/shm/write-test-XXXXXX";
    struct stat st1, st2;
    const char* other = mkdtemp(tmpl);
    if(other && stat(dir.c_str(), &st1) == 0 && stat(other, &st2) == 0 && st1.st_dev != st2.st_dev) {
      const std::string src = dir + "/mvfolder/", dest = std::string(other) + "/mvfolder/";
      createPath((src + "sub/").c_str());
      std::ofstream((src + "sub/a.svg").c_str()) << "data";
      std::ofstream((src + ".hidden").c_str()) << "hidden";
      check(symlink("sub/a.svg", (src + "link").c_str()) == 0, "symlink");
      check(moveFile(FSPath(src), FSPath(dest)), "move failed");
      check(readFile((dest + "sub/a.svg").c_str()) == "data" && readFile((dest + ".hidden").c_str()) == "hidden"
          && readFile((dest + "link").c_str()) == "data", "contents missing");
      check(access((dir + "/mvfolder").c_str(), F_OK) != 0, "source still exists");
      removeDir(FSPath(std::string(other) + "/"));
    }
    else
      details += "regress: no second filesystem for folder move test\n";
  }

  {
    section = "42: folder names containing a dot";
    check(FSPath("/a/Notes v1.2/").baseName() == "Notes v1.2", "got " + FSPath("/a/Notes v1.2/").baseName());
    check(FSPath("/a/notes v1.2.svgz").baseName() == "notes v1.2", "file name");
  }

  {
    section = "43: image picker doesn't change document folder";
    ScribbleConfig* cfg = ScribbleApp::cfg;
    const std::string prev = cfg->String("currFolder", "");
    const std::string docs = dir + "/docfolder/", pics = dir + "/picfolder/";
    createPath(docs.c_str());
    createPath(pics.c_str());
    cfg->set("currFolder", docs.c_str());
    DocumentList list(docs.c_str(), (dir + "/listtrash/").c_str());
    list.setup(ScribbleApp::win, DocumentList::OPEN_DOC);
    list.setup(ScribbleApp::win, DocumentList::CHOOSE_IMAGE, "png");
    list.setCurrDir(pics.c_str());
    check(cfg->String("currFolder") == docs, std::string("folder changed to ") + cfg->String("currFolder"));
    list.setup(ScribbleApp::win, DocumentList::OPEN_DOC);
    check(list.currDir.path == docs, "document list shows " + list.currDir.path);
    cfg->set("currFolder", prev.c_str());
  }

  {
    section = "44: cancel Save As for read-only file";
    const std::string path = dir + "/readonly.svgz";
    d()->newDocument();
    addStroke(0, "ro");
    check(d()->saveDocument(path.c_str(), Document::SAVE_FORCE), "save");
    d()->newDocument();
    chmod(path.c_str(), 0444);
    UiDriver ui(ScribbleApp::gui);
    Application::uiDriver = &ui;
    ui.onModal("Read-only", [](UiDriver& drv, Window*){ drv.click("button:OK"); });
    ui.onModal("", [](UiDriver&, Window* win){
      static_cast<DocumentList*>(win)->finish(DocumentList::REJECTED);
    });
    check(ScribbleApp::app->doOpenDocument(path), "reported as failed to open");
    Application::uiDriver = NULL;
    check(ui.nModals == 2, "dialogs shown: " + std::to_string(ui.nModals) + " " + joinStr(ui.errors, "; "));
    chmod(path.c_str(), 0644);
  }

  {
    section = "45: link dialog keeps typed URL";
    d()->newDocument();
    LinkDialog* dialog = new LinkDialog(d());
    dialog->hrefEdit->setText("http://example.com");
    dialog->bookmarkSelected(NULL);  // click on empty space in bookmark list
    check(dialog->hrefEdit->text() == "http://example.com", "got '" + dialog->hrefEdit->text() + "'");
    delete dialog;
  }

  {
    // stretch and spacer rects start w/ zero width; if they aren't resized, the toolbar hides most buttons
    section = "toolbar layout";
    Application::processEvents();
    Application::layoutAndDraw();
    UiDriver ui(ScribbleApp::gui);
    Widget* menubtn = ui.find("#actionOverflow_Menu");
    check(menubtn && menubtn->isDisplayed(), "menu button hidden");
  }

  {
    section = "46: free eraser on cropped image";
    Image img(100, 100);
    img.fill(Color::RED);
    SvgImage* node = new SvgImage(std::move(img), Rect::ltwh(0, 0, 50, 50));
    node->srcRect = Rect::ltwh(50, 50, 50, 50);  // bottom right quarter
    Element* e = new Element(node);
    check(e->freeErase(Point(25, 25), Point(25, 25), 5), "nothing erased");
    unsigned int* pixels = node->image()->pixels();
    check(!(pixels[75*100 + 75] & Color::A), "pixel under eraser not erased");
    check(pixels[50*100 + 50] & Color::A, "pixel elsewhere erased");
    e->deleteNode();
  }

  {
    section = "47: free eraser after scaling";
    Path2D path;
    path.moveTo(Point(0, 10));
    path.lineTo(Point(100, 10));
    SvgPath* node = new SvgPath(path);
    node->addClass(Element::STROKE_PEN_CLASS);
    node->setAttr<color_t>("fill", Color::NONE);
    setSvgStrokeColor(node, Color::BLACK);
    node->setAttr<float>("stroke-width", 2.0f);
    Element* e = new Element(node);
    e->freeErase(Point(500, 500), Point(500, 500), 5);  // caches points
    e->applyTransform(ScribbleTransform(Transform2D(2, 0, 0, 2, 0, 0), 2, 2));
    check(e->freeErase(Point(150, 20), Point(150, 20), 5), "eraser missed scaled stroke");
    e->deleteNode();
  }

  {
    section = "48: cancel crop of rotated image";
    d()->newDocument();
    Page* page = d()->document->pages[0];
    ScribbleArea* area = d()->activeArea;
    Image img(20, 20);
    img.fill(Color::RED);
    SvgImage* node = new SvgImage(std::move(img), Rect::ltwh(50, 50, 40, 40));
    node->setTransform(Transform2D::rotating(0.5));
    Element* image = new Element(node);
    d()->startAction(0);
    page->addStroke(image);
    d()->endAction();
    area->currPage = page;
    area->currPageNum = 0;
    area->currSelection = new Selection(page);
    area->currSelection->addStroke(image);
    area->currMode = MODE_CROPSEL;
    area->startCrop();
    check(area->currSelection->strokes.front() != image, "no copy made for rotated image");
    area->doCancelAction(false);
    check(area->currSelection && area->currSelection->count() == 1
        && area->currSelection->strokes.front() == image && image->isSelected(area->currSelection),
        "image not selected");
    area->clearSelection();
  }

  {
    section = "49: stroke eraser uses stroke width and fill";
    d()->newDocument();
    Page* page = d()->document->pages[0];
    // thick line, and filled rect (like a flat pen stroke)
    SvgPath* thick = new SvgPath(Path2D().addLine(Point(50, 100), Point(150, 100)));
    thick->setAttr<color_t>("fill", Color::NONE);
    setSvgStrokeColor(thick, Color::BLACK);
    thick->setAttr<float>("stroke-width", 40.0f);
    SvgPath* filled = new SvgPath(Path2D().addRect(Rect::ltwh(50, 200, 100, 40)));
    filled->setAttr<color_t>("fill", Color::BLACK);
    d()->startAction(0);
    page->addStroke(new Element(thick));
    page->addStroke(new Element(filled));
    d()->endAction();
    auto hits = [&](Point p) {
      Selection sel(page);
      PathSelector* selector = new PathSelector(&sel);  // owned by Selection
      sel.selMode = Selection::SELMODE_UNION;
      selector->selectPath(p, 2);
      return sel.count();
    };
    check(hits(Point(100, 112)) == 1, "inside wide stroke");
    check(hits(Point(100, 220)) == 1, "inside filled stroke");
    check(hits(Point(100, 130)) == 0 && hits(Point(100, 260)) == 0, "outside strokes");
  }

  {
    section = "50: small scroll steps";
    d()->newDocument();
    for(int ii = 0; ii < 3; ++ii)
      d()->newPage();
    ScribbleArea* area = d()->activeArea;
    area->scrollBy(0, 200);
    area->scrollBy(0, -100);
    const Dim start = area->yorigin + area->panyoffset;
    for(int ii = 0; ii < 100; ++ii)
      area->scrollBy(0, -0.4);
    check(std::abs(area->yorigin + area->panyoffset - start) > 1, "view didn't move");
  }

  {
    section = "51: miter corners of wide flat-tip pen";
    std::unique_ptr<StrokeBuilder> builder(
        StrokeBuilder::create(ScribblePen(Color::BLACK, 20, ScribblePen::TIP_FLAT)));
    builder->addInputPoint(StrokePoint(0, 0));
    builder->addInputPoint(StrokePoint(40, 100));
    builder->addInputPoint(StrokePoint(80, 0));
    const Rect dirty = builder->getDirty();
    Element* e = builder->finish();
    // corner extends 10/sin(atan(0.4)) = 26.9 below the point at y = 100
    check(dirty.bottom >= 126, "dirty area ends at " + std::to_string(dirty.bottom));
    check(e->bbox().bottom >= 126, "bounds end at " + std::to_string(e->bbox().bottom));
    e->deleteNode();
  }

  {
    section = "61: scrolling timer rate";
    d()->newDocument();
    for(int ii = 0; ii < 3; ++ii)
      d()->newPage();
    ScribbleArea* area = d()->activeArea;
    area->gotoPos(0, Point(0,0));
    check(ScribbleApp::cfg->Int("timerPeriod") <= 17, "scrolling slower than 60 fps");
    // autoscroll speed (per second) shouldn't depend on timer period
    scribbleMode->setMode(MODE_SELECTRECT);
    ie(200, 200, 1, pen, press);
    ie(200, area->getViewHeight() - 2, 1, pen);
    const Dim period = area->timerPeriod;
    auto scrolled = [&](Dim ms, int ticks) {
      area->timerPeriod = ms;
      const Dim start = area->yorigin + area->panyoffset;
      for(int ii = 0; ii < ticks; ++ii)
        area->doTimerEvent(0);
      return std::abs(area->yorigin + area->panyoffset - start);
    };
    const Dim slow = scrolled(33, 10);
    const Dim fast = scrolled(16.5, 20);
    area->timerPeriod = period;
    ie(0, 0, 1, pen, release);
    area->clearSelection();
    check(slow > 10 && std::abs(slow - fast) < 0.2*slow,
        "scrolled " + std::to_string(slow) + " then " + std::to_string(fast));
  }

  {
    section = "60: saving shrunk images";
    Image img(400, 400);
    img.fill(Color::RED);
    SvgImage* node = new SvgImage(std::move(img), Rect::ltwh(0, 0, 40, 40));
    Element* e = new Element(node);
    auto save = [&](){
      XmlStreamWriter xml;
      SvgWriter(xml).serialize(node);
      std::ostringstream out;
      xml.save(out);
      return out.str();
    };
    const std::string first = save();
    check(!node->image()->regionData.empty(), "encoded image not kept");
    check(save() == first, "different on second save");
    e->freeErase(Point(20, 20), Point(20, 20), 15);
    check(save() != first, "erasing not saved");
    node->srcRect = Rect::ltwh(0, 0, 100, 100);
    const std::string cropped = save();
    check(cropped != first, "crop not saved");
    e->deleteNode();
  }

  {
    section = "77: premultiplied alpha";  // as returned by Android image decoder
    // R, G, B, A: half transparent, opaque, fully transparent
    unsigned char px[] = {100, 50, 0, 128,  100, 50, 0, 255,  0, 0, 0, 0};
    Image img = Image::fromPixels(3, 1, px);
    img.unpremultiply();
    const unsigned char* out = img.constBytes();
    check(out[0] == 199 && out[1] == 100 && out[2] == 0 && out[3] == 128, "half transparent pixel");
    check(std::equal(px + 4, px + 12, out + 4), "opaque or transparent pixel changed");
  }

  {
    section = "54: no selection highlight while dragging";
    d()->newDocument();
    addStroke(0, "drag");
    ScribbleArea* area = d()->activeArea;
    area->gotoPos(0, Point(0,0));
    doCommand(ID_SELALL);
    scribbleMode->setMode(MODE_STROKE);
    // press inside the selection to move it
    const Point p = area->dimToScreen(area->pageDimToDim(area->currSelection->getBBox().center()));
    auto hidden = [&](){ return area->currSelection && area->currSelection->highlightHidden(); };
    ie(p.x, p.y, 1, pen, press);
    check(!hidden(), "hidden before moving");
    ie(p.x + 20, p.y + 20, 1, pen);
    check(hidden(), "shown while dragging");
    ie(0, 0, 1, pen, release);
    check(area->currSelection && !hidden(), "not shown after release");
    ie(p.x + 20, p.y + 20, 1, pen, press);
    ie(p.x + 40, p.y + 40, 1, pen);
    area->doCancelAction();
    check(!hidden(), "not shown after cancel");
    ie(0, 0, 1, pen, release);
    area->clearSelection();
  }

  {
    section = "53: frames while panning and zooming match a full redraw";
    d()->newDocument();
    ScribbleArea* area = d()->activeArea;
    area->gotoPos(0, Point(0,0));
    d()->newPage();
    area->gotoPos(0, Point(0,0));
    scribbleMode->setMode(MODE_STROKE);
    for(Dim y = 20; y < 700; y += 45) {
      for(Dim x = 20; x < 700; x += 45)
        s3(x, y);
    }
    doCommand(ID_ZOOMIN);
    doCommand(ID_ZOOMIN);  // so there is something to pan horizontally
    drawFrame();
    const bool gl = Application::glRender;
    // number of pixels which differ between the window and a full redraw from the strokes
    auto differsFromFull = [&](){
      Image shown = headlessReadWindow();
      area->repaintAll();
      area->doRefresh();
      drawFrame();
      check(!area->drewSnapshot(), "full redraw used the copy of the content");
      Image full = headlessReadWindow();
      // GPU may round antialiased edges differently by a level or two when drawn at a shifted position
      int ndiff = 0;
      for(int ii = 0; ii < shown.width*shown.height; ++ii) {
        const uint32_t a = shown.pixels()[ii], b = full.pixels()[ii];
        for(int c = 0; c < 32; c += 8) {
          if(std::abs(int((a >> c) & 0xFF) - int((b >> c) & 0xFF)) > 2) {
            ++ndiff;
            break;
          }
        }
      }
      return ndiff;
    };

    scribbleMode->setMode(MODE_PAN);
    ie(400, 400, 1, pen, press);
    drawFrame();
    // small and large steps in both directions, including ones which need a new copy of the content
    const Point pans[] = {{396, 390}, {371, 327}, {330, 250}, {360, 80}, {500, 300}, {503, 301}, {200, 500}};
    for(const Point& p : pans) {
      ie(p.x, p.y, 1, pen);
      drawFrame();
      check(area->drewSnapshot() == gl, "copy of content not used while panning");
      const int ndiff = differsFromFull();
      check(ndiff == 0, fstring("%d pixels wrong after panning to %.0f, %.0f", ndiff, p.x, p.y));
    }
    // content changed by something else while panning (e.g., another user of a shared whiteboard)
    ie(210, 480, 1, pen);
    drawFrame();
    const Point mid = area->dimToPageDim(area->screenToDim(Point(300, 300)));
    Element* added = testStroke("panadd", mid.x, mid.y);
    const int pagenum = area->currPageNum;
    d()->startAction(pagenum);
    d()->document->pages[pagenum]->addStroke(added);
    d()->endAction();
    d()->doRefresh();
    drawFrame();
    check(!area->drewSnapshot(), "copy of content used after content changed");
    ie(0, 0, 1, pen, release);
    drawFrame();
    check(!area->drewSnapshot(), "copy of content used after release");
    check(differsFromFull() == 0, "wrong pixels after release");

    // pinch zoom: the copy is stretched until the gesture ends
    const inputevent_t dn = INPUTEVENT_PRESS, mv = INPUTEVENT_MOVE, up = INPUTEVENT_RELEASE;
    const Dim zoom0 = area->getZoom();
    mtinput(dn, 350, 400, dn, 450, 400);
    drawFrame();
    for(int ii = 1; ii <= 8; ++ii) {
      mtinput(mv, 350 - 5*ii, 400, mv, 450 + 5*ii, 400);
      drawFrame();
    }
    check(area->getZoom() != zoom0 && area->drewSnapshot() == gl, "copy of content not used while zooming");
    mtinput(up, 310, 400, up, 490, 400);
    drawFrame();
    check(!area->drewSnapshot(), "copy of content used after zooming");
    check(differsFromFull() == 0, "wrong pixels after zooming");
    doCommand(ID_RESETZOOM);
    drawFrame();
  }

  d()->newDocument();
  resultStr = details + fstring("regression tests: %d checks completed in %d ms: %d failed", nchecks,
      int(mSecSinceEpoch() - t0), nFailed);
}

#endif
