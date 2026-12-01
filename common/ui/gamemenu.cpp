#include "gamemenu.h"
#include "ui/cursorshape.h"

#include <Tempest/Painter>
#include <Tempest/Log>
#include <Tempest/TextCodec>
#include <Tempest/Dialog>

#include <algorithm>
#include <cctype>
#include <unordered_map>

#include "utils/string_frm.h"
#include "world/objects/npc.h"
#include "world/world.h"
#include "ui/menuroot.h"
#ifdef OPENGOTHIC_TOUCH_UI
#include "ui/touchdraw.h"
#endif
#include "utils/gthfont.h"
#include "utils/fileutil.h"
#include "utils/keycodec.h"
#include "game/definitions/musicdefinitions.h"
#include "game/serialize.h"
#include "game/savegameheader.h"
#include "game/nboptions.h"
#include "game/gamescript.h"
#include "gothic.h"
#include "resources.h"
#include "build.h"
#ifdef OPENGOTHIC_TOUCH_UI
#include "touchassets.h"
#endif

using namespace Tempest;

static const float scriptDiv=8192.0f;

struct GameMenu::ListContentDialog : Dialog {
  ListContentDialog(Item& textView):textView(textView) {
    setFocusPolicy(ClickFocus);
    setCursorShape(HiddenCursor);
    setFocus(true);
    }

  void mouseDownEvent(MouseEvent& e) override {
    if(e.button==Event::ButtonRight) {
      close();
      }
    }

  void mouseWheelEvent(Tempest::MouseEvent& event) override {
    onMove(-event.delta);
    }

  void keyDownEvent(KeyEvent &e) override { e.accept(); }
  void keyUpEvent  (KeyEvent &e) override {
    if(e.key==Event::K_ESCAPE) {
      close();
      return;
      }
    if(e.key==Event::K_W || e.key==Event::K_Up) {
      onMove(-1);
      }
    if(e.key==Event::K_S || e.key==Event::K_Down) {
      onMove(+1);
      }
    }

  void onMove(int dy) {
    if(dy<0) {
      if(textView.scroll>0)
        textView.scroll--;
      }
    if(dy>0) {
      // will be clamped at draw
      textView.scroll++;
      }
    }

  void paintEvent (PaintEvent&) override {}
  void paintShadow(PaintEvent&) override {}

  Item& textView;
  };

struct GameMenu::ListViewDialog : Dialog {
  ListViewDialog(GameMenu& owner, Item& list):owner(owner),list(list){
    setFocusPolicy(ClickFocus);
    setCursorShape(HiddenCursor);
    setFocus(true);
    status = toStatus(list.handle->user_string[0]);
    }

  void mouseDownEvent(MouseEvent& e) override {
    if(e.button==Event::ButtonLeft) {
      showQuest();
      }
    if(e.button==Event::ButtonRight) {
      close();
      }
    }

  void showQuest() {
    auto  prev = owner.curItem;
    auto* next = owner.selectedContentItem(&list);
    auto* ql   = selectedQuest();
    if(next==nullptr || ql==nullptr)
      return;

    auto vis = next->visible;
    next->visible = true;

    std::string text;
    for(size_t i=0; i<ql->entry.size(); ++i) {
      text += ql->entry[i];
      if(i+1<ql->entry.size())
        text+="\n---\n";
      }
    next->scroll          = 0;
    next->handle->text[0] = text;

    for(uint32_t i=0; i<zenkit::IMenu::item_count; ++i)
      if(&owner.hItems[i]==next) {
        owner.curItem = i;
        break;
        }

    ListContentDialog dlg(*next);
    dlg.resize(owner.owner.size());
    dlg.exec();
    next->visible = vis;
    owner.curItem = prev;
    }

  void keyDownEvent(KeyEvent &e) override { e.accept(); }

  void keyRepeatEvent(KeyEvent &e) override {
    keyUpEvent(e);
    }

  void keyUpEvent  (KeyEvent &e) override {
    if(e.key==Event::K_Return) {
      showQuest();
      return;
      }
    if(e.key==Event::K_ESCAPE) {
      close();
      return;
      }
    if(e.key==Event::K_W || e.key==Event::K_Up) {
      onMove(-1);
      }
    if(e.key==Event::K_S || e.key==Event::K_Down) {
      onMove(+1);
      }
    }

  void mouseWheelEvent(Tempest::MouseEvent& event) override {
    onMove(-event.delta);
    }

  void onMove(int dy) {
    if(dy<0) {
      if(list.value>0)
        list.value--;
      }
    if(dy>0) {
      const size_t num = numQuests();
      if(list.value+1<int(num))
        list.value++;
      }
    update();
    }

  void paintEvent (PaintEvent&) override {}
  void paintShadow(PaintEvent&) override {}

  size_t numQuests() const {
    return size_t(GameMenu::numQuests(Gothic::inst().questLog(),status));
    }

  const QuestLog::Quest* selectedQuest() const {
    int32_t num = 0;
    if(auto ql=Gothic::inst().questLog()) {
      for(size_t i=0; i<ql->questCount(); ++i) {
        auto& quest = ql->quest(ql->questCount()-i-1);
        if(!isCompatible(quest,status))
          continue;
        if(num==list.value)
          return &quest;
        ++num;
        }
      }
    return nullptr;
    }

  GameMenu& owner;
  Item&     list;
  QuestStat status = QuestStat::Log;
  };

struct GameMenu::KeyEditDialog : Dialog {
  KeyEditDialog(){
    setFocusPolicy(ClickFocus);
    setCursorShape(HiddenCursor);
    setFocus(true);
    }
  void keyDownEvent(KeyEvent &e) override { e.accept(); }
  void keyUpEvent  (KeyEvent &e) override {
    close();
    key = e.key;
    }

  void mouseDownEvent(MouseEvent& e) override { e.accept(); }
  void mouseUpEvent  (MouseEvent& e) override {
    close();
    mkey = e.button;
    }

  void paintEvent (PaintEvent&) override {}
  void paintShadow(PaintEvent&) override {}

  Event::KeyType     key  = Event::K_ESCAPE;
  Event::MouseButton mkey = Event::ButtonNone;
  };

struct GameMenu::SavNameDialog : Dialog {
  SavNameDialog(std::string& text):text(text), text0(text) {
    setFocusPolicy(ClickFocus);
    setCursorShape(HiddenCursor);
    setFocus(true);
    }

  void mouseDownEvent(MouseEvent& e) override { e.accept(); }
  void mouseUpEvent  (MouseEvent&) override {
    close();
    accepted = true;
    }

  void keyDownEvent(KeyEvent &e) override { e.accept(); }
  void keyUpEvent  (KeyEvent &e) override {
    update();

    if(e.key==Event::K_ESCAPE) {
      text = text0;
      close();
      return;
      }
    if(e.key==Event::K_Return) {
      accepted = true;
      close();
      return;
      }
    if(e.key==Event::K_Back && text.size()>0) {
      text.pop_back();
      return;
      }

    char ch[2] = {'\0','\0'};
    if(('a'<=e.code && e.code<='z') || ('A'<=e.code && e.code<='Z')  ||
       ('0'<=e.code && e.code<='9') || e.code==' ' || e.code=='.')
      ch[0] = char(e.code);
    if(ch[0]=='\0')
      return;
    text = text + ch;
    }

  void paintEvent (PaintEvent&) override {}
  void paintShadow(PaintEvent&) override {}

  std::string& text;
  std::string  text0;

  bool         accepted = false;
  };

GameMenu::GameMenu(MenuRoot &owner, KeyCodec& keyCodec, zenkit::DaedalusVm& vm, std::string_view menuSection, KeyCodec::Action kClose)
  :owner(owner), keyCodec(keyCodec), vm(&vm), kClose(kClose) {
  setCursorShape(HiddenCursor);
  timer.timeout.bind(this,&GameMenu::onTick);
  timer.start(100);

  textBuf.reserve(64);
  {
  std::string section(menuSection);
  for(auto& ch:section)
    ch = char(std::toupper(static_cast<unsigned char>(ch)));
  statusMenu = section.find("STATUS")!=std::string::npos && section.find("LOG")==std::string::npos;
  }

  auto* menuSectionSymbol = vm.find_symbol_by_name(menuSection);
  if(menuSectionSymbol!=nullptr) {
    menu = vm.init_instance<zenkit::IMenu>(menuSectionSymbol);
    } else {
    Tempest::Log::e("Cannot initialize menu ", menuSection, ": Symbol not found.");
    menu = std::make_shared<zenkit::IMenu>();
    }

  back = Resources::loadTexture(menu->back_pic);
#ifdef OPENGOTHIC_TOUCH_UI
  int savesKind = -1;
  {
    // character sheet and log keep their original layout
    std::string section(menuSection);
    for(auto& ch:section)
      ch = char(std::toupper(static_cast<unsigned char>(ch)));
    touch.log    = section.find("MENU_LOG")!=std::string::npos && section.find("STATUS")==std::string::npos;
    touch.list = section.find("STATUS")==std::string::npos && section.find("LOG")==std::string::npos;

    const bool loadScreen = section.find("SAVEGAME_LOAD")!=std::string::npos;
    const bool saveScreen = section.find("SAVEGAME_SAVE")!=std::string::npos;
    if(loadScreen || saveScreen) {
      touch.list = false;
      touch.log  = false;
      savesKind = loadScreen ? 0 : 1;
      }
    if(section=="MENU_OPTIONS") {
      optView.host = true;
      touch.list   = false;
      }
  }
#endif

  initItems();
  if(statusMenu && menu->items[0]=="MENU_ITEM_STATUS_HEADING" && menu->items[1].empty())
    initNbStatus();
#ifdef OPENGOTHIC_TOUCH_UI
  if(savesKind>=0)
    saves.reset(new SaveScreen(savesKind==0 ? SaveScreen::Load : SaveScreen::Save,scanPolish()));
#endif
  float infoX = 1000.0f/scriptDiv;
  float infoY = 7500.0f/scriptDiv;

  // There could be script-defined values
  if(vm.find_symbol_by_name("MENU_INFO_X") != nullptr && vm.find_symbol_by_name("MENU_INFO_X") != nullptr) {
    auto* symX = vm.find_symbol_by_name("MENU_INFO_X");
    auto* symY = vm.find_symbol_by_name("MENU_INFO_Y");

    infoX = float(symX->get_int())/scriptDiv;
    infoY = float(symY->get_int())/scriptDiv;
    }
  setPosition(int(infoX*float(w())),int(infoY*float(h())));

  setSelection(Gothic::inst().isInGameAndAlive() ? menu->default_ingame : menu->default_outgame);
  updateValues();
  slider = Resources::loadTexture("MENU_SLIDER_POS.TGA");

  up     = Resources::loadTexture("O.TGA");
  down   = Resources::loadTexture("U.TGA");

  Gothic::inst().pushPause();
  }

GameMenu::~GameMenu() {
  if(statusMenu) {
    if(auto w = Gothic::inst().world())
      w->script().dmaStatusScreen(false);
    }
  Gothic::flushSettings();
  Gothic::inst().popPause();
  Resources::device().waitIdle(); // safe-delete savethumb
  }

void GameMenu::resetVm(zenkit::DaedalusVm* inVm) {
  vm = inVm;
  for(int i=0; i<zenkit::IMenu::item_count; ++i){
    hItems[i].handle = nullptr;
    }
#ifdef OPENGOTHIC_TOUCH_UI
  if(optView.pane!=nullptr)
    optView.pane->resetVm(inVm);
#endif
  if(vm==nullptr)
    return;
  initItems();
  updateValues();
  }

// New Balance redefines the constants of the log: LOG_SUCCESS = 4 (Obsolete for the engine) and uses
// LOG_FAILED (3) for the bestiary. Its MENU.DAT shows the finished quests in the list "FAILEDMISSIONS"
// (button "Zakończone zadania") and the bestiary in the list "OLDMISSIONS" (button "Bestiariusz").
static bool nbLogMenu = false;

GameMenu::QuestStat GameMenu::toStatus(std::string_view str) {
  if(nbLogMenu) {
    if(str=="FAILEDMISSIONS")
      return QuestStat::NbDone;
    if(str=="OLDMISSIONS")
      return QuestStat::Failed;
    }
  if(str=="CURRENTMISSIONS")
    return QuestStat::Current;
  if(str=="OLDMISSIONS")
    return QuestStat::Old;
  if(str=="FAILEDMISSIONS")
    return QuestStat::Failed;
  if(str=="LOG")
    return QuestStat::Log;
  return QuestStat::Log;
  }

bool GameMenu::isCompatible(const QuestLog::Quest& q, QuestStat st) {
  if(q.section==QuestLog::Section::Note && st==QuestStat::Log)
    return true;
  if(st==QuestStat::NbDone)
    return q.section!=QuestLog::Section::Note &&
           (q.status==QuestLog::Status::Success || q.status==QuestLog::Status::Obsolete);
  return (uint8_t(q.status)==uint8_t(st) && q.section!=QuestLog::Section::Note);
  }

int32_t GameMenu::numQuests(const QuestLog* ql, QuestStat st) {
  if(ql==nullptr)
    return 0;
  int32_t num = 0;
  for(size_t i=0; i<ql->questCount(); ++i)
    if(isCompatible(ql->quest(i),st))
      ++num;
  return num;
  }

/// Returning New Balance: a text of GOTHIC.DAT (RX_MENU_TITLE_STR_...) in the language of the game.
/// In the main menu there are no scripts of the game yet, then they are read once and the texts kept.
// Returning New Balance: the status screen
struct NbStatRow { char kind; const char* label; const char* a; const char* b; };
struct NbStatTab { const char* pl; const char* en; std::vector<NbStatRow> rows; };
static const std::vector<NbStatTab>& nbStatTabs() {
  // NB fix 258: the five pages of the PC panel (screenshots 27.11): the order of the sections and the texts like there
  static const std::vector<NbStatTab> tabs = {
    {"Posta\xE6", "Character", {
      {'H', "Informacje", nullptr, nullptr},
      {'E', "Gildia:", "guild", nullptr},
      {'E', "Do\x9Cwiadczenie:", "expnext", nullptr},
      {'E', "Punkty nauki:", "lp", nullptr},
      {'H', "Statystyki", nullptr, nullptr},
      {'E', "Poziom bohatera:", "level", nullptr},
      {'E', "Do\x9Cw. do nast. poziomu:", "tonext", nullptr},
      {'S', "Rozdzia\xB3:", "SKAPITEL", nullptr},
      {'S', "Ilo\x9C\xE6 dni:", "SALLDAY", nullptr},
      {'E', "Czas w grze:", "playtime", nullptr},
      {'B', "", nullptr, nullptr},
      {'E', "Wykonane zadania:", "quests", nullptr},
      {'S', "Karma Innosa:", "SINNOSKARMA", nullptr},
      {'S', "Karma Beliara:", "SBELIARKARMA", nullptr},
      }},
    {"Umiej\xEAtno\x9C""ci", "Skills", {
      {'H', "Statystyki", nullptr, nullptr},
      {'D', "Si\xB3""a:", "str", "SREALSTR"},
      {'D', "Zr\xEA""czno\x9C\xE6:", "dex", "SREALDEX"},
      {'E', "Zdrowie:", "hp", nullptr},
      {'E', "Wytrzyma\xB3o\x9C\xE6:", "stamina", nullptr},
      {'E', "Mana:", "mana", "SREALMANA"},
      {'S', "Inteligencja:", "SINTELLECT", nullptr},
      {'S', "Magiczna moc:", "SSTATUSMAGICPOWER", nullptr},
      {'H', "Umiej\xEAtno\x9C""ci walki", nullptr, nullptr},
      {'T', "Bro\xF1 jednor\xEA""czna:", "t1", "SMASTERY1H"},
      {'T', "Bro\xF1 dwur\xEA""czna:", "t2", "SMASTERY2H"},
      {'T', "\xA3uk:", "t3", "SMASTERYBOW"},
      {'T', "Kusza:", "t4", "SMASTERYCBOW"},
      {'U', "Tarcza:", "SSHIELD", "SMASTERYSHLD"},
      {'B', "", nullptr, nullptr},
      {'S', "Dwie bronie:", "SDUALWEAPON", nullptr},
      {'S', "Orkowe bronie:", "SORCWEAPON", nullptr},
      }},
    {"Rzemios\xB3o", "Crafting", {
      {'H', "Poziom trudno\x9C""ci", nullptr, nullptr},
      {'N', "", "SHARDLVL", nullptr},
      {'B', "", nullptr, nullptr},
      {'S', "Tryb zaawansowany:", "SHARDKSAIMODE", nullptr},
      {'S', "Tryb SnC:", "SHARDSNC", nullptr},
      {'S', "PN / Poziom:", "SSTATUSLP", nullptr},
      {'S', "Zdrowie / poziom:", "SSTATUSHP", nullptr},
      {'S', "Do\x9Cwiadczenie z walk:", "SSTATUSEXP", nullptr},
      {'S', "Zdrowie przeciwnik\xF3w:", "SSTATUSMONSTER", nullptr},
      {'S', "Si\xB3""a przeciwnik\xF3w:", "SSTATUSMONSTERPOWER", nullptr},
      {'S', "Ochrona przeciwnik\xF3w:", "SSTATUSMONSTERPROT", nullptr},
      {'B', "", nullptr, nullptr},
      {'S', "Przywracanie z mikstur:", "SSTATUSPOTIONS", nullptr},
      {'S', "Pu\xB3""apki:", "SSTATUSTRAPS", nullptr},
      {'S', "Sen:", "SSTATUSSLEEP", nullptr},
      {'S', "G\xB3\xF3""d/Pragnienie/Zm\xEA""czenie:", "SSTATUSHUNGER", nullptr},
      {'H', "Osi\xB9gni\xEA""cia", nullptr, nullptr},
      {'S', "Punkty wyzwa\xF1:", "SRANKPOINTS", nullptr},
      {'S', "Status:", "SGRADE", nullptr},
      {'H', "Umiej\xEAtno\x9C""ci tworzenia", nullptr, nullptr},
      {'U', "Kowalstwo:", "SSTATUSSMTH", "SMASTERYSMTH"},
      {'U', "Alchemia:", "SSTATUSALKH", "SMASTERYALKH"},
      {'U', "Tworzenie run:", "SSTATUSRUNE", "SMASTERYRUNE"},
      {'S', "Wydobycie \xBF""elaza:", "SMASTERYORE", nullptr},
      {'S', "Wydobycie z\xB3ota:", "SMASTERYGOLD", nullptr},
      {'S', "Tworzenie bi\xBFuterii:", "SSTATUSJEW", nullptr},
      {'B', "", nullptr, nullptr},
      {'S', "Przetapianie rudy \xBF""elaza:", "SSTATUSPLAVKA", nullptr},
      {'S', "Przetapianie orkowej broni:", "SSTATUSORCPLAVKA", nullptr},
      {'S', "Przetapianie z\xB3ota:", "SSTATUSGOLDSMTH", nullptr},
      {'S', "Ostrzenie broni:", "SSTATUSSHARP", nullptr},
      {'H', "Umiej\xEAtno\x9C""ci z\xB3odziejskie", nullptr, nullptr},
      {'U', "Kradzie\xBF kieszonkowa:", "SSTATUSTHFT", "SMASTERYTHFT"},
      {'U', "Otwieranie zamk\xF3w:", "SSTATUSBRK", "SMASTERYBRK"},
      {'S', "Skradanie:", "SSTATUSSTL", nullptr},
      {'S', "Akrobatyka:", "SSTATUSACRO", nullptr},
      {'H', "Tworzenie broni i pancerzy", nullptr, nullptr},
      {'S', "Tworzenie broni z rudy:", "SSTATUSMAGICSMTH", nullptr},
      {'S', "Tworzenie szpad:", "SSTATUSSPAGESMTH", nullptr},
      {'S', "Tworzenie orkowych broni:", "SSTATUSORCWPSMTH", nullptr},
      {'S', "Pancerz - tworzenie:", "SSTATUSMAKEARMOR", nullptr},
      {'S', "Pancerz - wzmacnianie:", "SSTATUSARMORSMTH", nullptr},
      {'S', "Tworzenie \xB3uk\xF3w:", "SSTATUSMAKEBOW", nullptr},
      {'H', "Tworzenie strza\xB3 i be\xB3t\xF3w", nullptr, nullptr},
      {'S', "Zwyk\xB3""e:", "SSTATUSARROW", nullptr},
      {'S', "Ogniste strza\xB3y:", "SSTATUSFIREARROW", nullptr},
      {'S', "Magiczne strza\xB3y:", "SSTATUSMAGICARROW", nullptr},
      {'S', "Zatrute strza\xB3y:", "SSTATUSPOISONARROW", nullptr},
      {'S', "Po\x9Cwi\xEA""cone strza\xB3y:", "SSTATUSBLESSARROW", nullptr},
      {'S', "Kerenowe strza\xB3y:", "SSTATUSOREARROW", nullptr},
      {'S', "Wybuchaj\xB9""ce (strza\xB3y/be\xB3ty):", "ZSTATUSEXPLOSIVEARROW", nullptr},
      {'K', "Ostre (be\xB3ty):", "KNOW_HOW_TO_MAKE_SHARP_BOLT", nullptr},
      {'K', "Mia\xBF""d\xBF\xB9""ce (be\xB3ty):", "KNOW_HOW_TO_MAKE_CRUSHING_BOLT", nullptr},
      {'K', "Przebijaj\xB9""ce (be\xB3ty):", "KNOW_HOW_TO_MAKE_PIERCING_BOLT", nullptr},
      {'H', "Umiej\xEAtno\x9C""ci specjalne", nullptr, nullptr},
      {'S', "Sakta Nomen:", "SSTATUSSACTANOMEN", nullptr},
      {'S', "Przeszywaj\xB9""cy strza\xB3:", "SSTATUSTRUESHOT", nullptr},
      {'S', "\xA3""apanie dusz:", "SSTATUSCAPSOUL", nullptr},
      {'H', "Specjalne dary bog\xF3w", nullptr, nullptr},
      {'S', "Moc magiczna", "SSTATUSMAGICPOWER", nullptr},
      {'S', "Magiczna tarcza", "SSTATUSMAGICSHIELD", nullptr},
      {'S', "Dodat. obr. dla broni jednor\xEA""cznej", "SSTATUSWARPERC1H", nullptr},
      {'S', "Dodat. obr. dla broni dwur\xEA""cznej", "SSTATUSWARPERC2H", nullptr},
      {'S', "@RX_STR_STAT_GODGIFT2HCOMMON", "SSTATUSWARPERC2HCOMMON", nullptr},
      {'S', "@RX_STR_STAT_GODGIFT1HSHIELD", "SSTATUSWARSHIELDCOMMON", nullptr},
      {'S', "@RX_STR_STAT_GODGIFTDUAL", "RX_STR_STAT_GODGIFTDUAL_VAL", nullptr},
      {'S', "@RX_STR_STAT_GODGIFTBOW", "RX_STR_STAT_GODGIFTBOW_VAL", nullptr},
      {'S', "@RX_STR_STAT_GODGIFTMANA", "RX_STR_STAT_GODGIFTMANA_VAL", nullptr},
      {'S', "@RX_STR_STAT_GODGIFTSUMMON", "RX_STR_STAT_GODGIFTSUMMON_VAL", nullptr},
      {'H', "Umiej\xEAtno\x9C""ci magiczne", nullptr, nullptr},
      {'S', "Kr\xB9g magii:", "SSTATUSCIRC", nullptr},
      {'S', "Demonologia:", "SSTATUSDMN", nullptr},
      {'S', "Tworzenie zwoj\xF3w:", "SSTATUSMAGSCROLLS", nullptr},
      {'H', "Umiej\xEAtno\x9C""ci lingwistyczne", nullptr, nullptr},
      {'U', "Retoryka:", "SSTATUSRHET", "SSTATUSRHETVALUE"},
      {'S', "J\xEAzyk ork\xF3w:", "SSTATUSORCL", nullptr},
      {'S', "J\xEAzyk budowniczych:", "SSTATUSANCL", nullptr},
      {'S', "J\xEAzyk druid\xF3w:", "SSTATUSDRUIDL", nullptr},
      {'S', "J\xEAzyk demon\xF3w:", "SSTATUSDEML", nullptr},
      {'H', "Umiej\xEAtno\x9C""ci regeneracji", nullptr, nullptr},
      {'S', "Zdrowie:", "SSTATUSREGENHP", nullptr},
      {'S', "Mana:", "SSTATUSREGENMANA", nullptr},
      {'S', "Wytrzyma\xB3o\x9C\xE6:", "SSTATUSREGENSTAM", nullptr},
      {'H', "Trofea", nullptr, nullptr},
      {'S', "Mi\xEAso:", "SSTATUSMEAT", nullptr},
      {'S', "Sk\xF3rowanie:", "SSTATUSHUNTSKIN", nullptr},
      {'S', "Sk\xF3rowanie gad\xF3w:", "SSTATUSHUNTREPSKIN", nullptr},
      {'S', "K\xB3y:", "SSTATUSHUNTTEETH", nullptr},
      {'S', "Pazury:", "SSTATUSHUNTCLAW", nullptr},
      {'S', "P\xB3ytki pancerza pe\xB3zacza:", "SSTATUSHUNTCRWL", nullptr},
      {'S', "\xAFuwaczki:", "SSTATUSHUNTMNDB", nullptr},
      {'S', "Skrzyd\xB3""a:", "SSTATUSHUNTWING", nullptr},
      {'S', "\xAF\xB9""d\xB3""a:", "SSTATUSHUNTSTING", nullptr},
      {'S', "Serca:", "SSTATUSHUNTHEART", nullptr},
      {'S', "Rogi cieniostwora:", "SSTATUSHUNTSHWHORN", nullptr},
      {'S', "Rogi smoczego z\xEA""bacza:", "SSTATUSHUNTSNAPHORN", nullptr},
      {'S', "J\xEAzyki ognistego jaszczura:", "SSTATUSHUNTFIRELANG", nullptr},
      {'S', "Smocze \xB3uski:", "SSTATUSHUNTDRAGSCALE", nullptr},
      {'S', "Smocza krew:", "SSTATUSHUNTDRAGBLOOD", nullptr},
      {'H', "Gotowanie", nullptr, nullptr},
      {'S', "Zupy:", "SSTATUSHERDSOUP", nullptr},
      {'S', "Kompoty:", "SSTATUSHERDCOMPOT", nullptr},
      {'S', "Ciasta:", "SSTATUSHERDCAKE", nullptr},
      {'H', "STATYSTYKI BOHATERA", nullptr, nullptr},
      {'V', "Zabici ludzie/potwory", "SPEOPLEKILLED", "SMONSTERKILLED"},
      {'W', "Zabito wrog\xF3w Innosa:", "INNOSBONUSCOUNT", nullptr},
      {'W', "Zabito zwyk\xB3ych ludzi:", "BELIARBONUSCOUNT", nullptr},
      {'W', "Bonusowe punkty nauki", "RX_LPBONUS", nullptr},
      {'B', "", nullptr, nullptr},
      {'W', "Reputacja u ork\xF3w", "ORCRESPECT", nullptr},
      {'W', "Reputacja u z\xB3odziei", "THIEF_REPUTATION", nullptr},
      {'H', "Alchemia", nullptr, nullptr},
      {'I', "Bonus do\x9Cw.", "RX_CRAFT_ALCHEXP", nullptr},
      {'L', "Bonus INTa", "OVERALLBONUSALCHEMY", "10"},
      {'H', "Kowalstwo", nullptr, nullptr},
      {'I', "Bonus do\x9Cw.", "RX_CRAFT_SMITHEXP", nullptr},
      {'L', "Bonus si\xB3y", "OVERALLBONUSSMITH", "5"},
      {'H', "Tworzenie run", nullptr, nullptr},
      {'I', "Bonus do\x9Cw.", "RX_CRAFT_RUNESEXP", nullptr},
      {'L', "Bonus INTa", "OVERALLBONUSRUNES", "10"},
      {'H', "Kradzie\xBF kieszonkowa", nullptr, nullptr},
      {'I', "Bonus do\x9Cw.", "RX_CRAFT_THIEFEXP", nullptr},
      {'I', "Skradzione z\xB3oto", "RX_MONEYGOTTHIEF", nullptr},
      {'H', "U\xBFyte/Stworzone/Wszystkie Bonusy", nullptr, nullptr},
      {'X', "Eliksir \xBFycia", "RX_USED_POPERM_HEALTH", "RX_USED_POPERM_HEALTH_CREATED:15"},
      {'X', "Eliksir \xBFycia (20 zdrowia)", "RX_USED_POPERM_HEALTHCRAFT", ":20"},
      {'X', "Eliksir si\xB3y", "RX_USED_POPERM_STR", "RX_USED_POPERM_STR_CREATED:2"},
      {'X', "Eliksir zr\xEA""czno\x9C""ci", "RX_USED_POPERM_DEX", "RX_USED_POPERM_DEX_CREATED:2"},
      {'X', "Eliksir ducha", "RX_USED_POPERM_MANA", "RX_USED_POPERM_MANA_CREATED:2"},
      {'X', "Eliksir ducha (4 many)", "RX_USED_POPERM_MANACRAFT", "RX_USED_POPERM_MANACRAFT_CREATED:4"},
      {'X', "Eliksir Umys\xB3u", "RX_USED_POPERM_INT", "RX_USED_POPERM_INT_CREATED:2"},
      {'X', "Eliksir wytrzyma\xB3o\x9C""ci", "RX_USED_POPERM_STAMINA", "RX_USED_POPERM_STAMINA_CREATED:10"},
      {'B', "", nullptr, nullptr},
      {'H', "U\xBFyte/Stworzone/Wszystkie Bonusy", nullptr, nullptr},
      {'X', "Kompot z le\x9Cnych jag\xF3""d", "RX_USEDCOMPOTE0", "RX_USEDCOMPOTE0_CREATED:10"},
      {'X', "Kompot z polnych jag\xF3""d", "RX_USEDCOMPOTE1", "RX_USEDCOMPOTE1_CREATED:10"},
      {'X', "Wino Zapomnienia", "RX_USEITFO_EALBALZAMTWO", "RX_USEITFO_EALBALZAMTWO_CREATED:12"},
      {'X', "Wino 'Balsam Opatrzno\x9C""ci'", "RX_USEITFO_EALBALZAM", "RX_USEITFO_EALBALZAM_CREATED:3"},
      {'H', "U\xBFyte/Stworzone/Wszystkie Bonusy", nullptr, nullptr},
      {'X', "Szarlotka", "RX_USEDAPPLEPIE", "RX_USEDAPPLEPIE_CREATED:10"},
      {'X', "Ciasto mi\xEAsne", "RX_USEDMEATPIE", "RX_USEDMEATPIE_CREATED:1"},
      {'X', "Ciasto rybne", "RX_USEDFISHPIE", "RX_USEDFISHPIE_CREATED:1"},
      {'X', "Ciasto grzybowe", "RX_USEDMUSHPIE", "RX_USEDMUSHPIE_CREATED:2"},
      {'X', "Ciasto miodowe", "RX_USEDHONEYPIE", "RX_USEDHONEYPIE_CREATED:2"},
      {'B', "", nullptr, nullptr},
      {'X', "Gulasz z ciemnych grzyb\xF3w", "RX_USEITFO_POTTAGE_MUSHROOM_BLACK", "RX_USEITFO_POTTAGE_MUSHROOM_BLACK_CREATED:1"},
      {'X', "Gulasz z mi\xEAsnych grzyb\xF3w", "RX_USEITFO_POTTAGE_MUSHROOM", "RX_USEITFO_POTTAGE_MUSHROOM_CREATED:1"},
      {'H', "U\xBFyte/Wszystkie Bonusy", nullptr, nullptr},
      {'Y', "Kamienna Tablica Uzdrowiciela", "RX_USEDPLATEHEALTH", "10"},
      {'Y', "Kamienna Tablica Wojownika", "RX_USEDPLATESTR", "1"},
      {'Y', "Kamienna Tablica \xA3owcy", "RX_USEDPLATEDEX", "1"},
      {'Y', "Kamienna Tablica Kap\xB3""ana", "RX_USEDPLATEMANA", "2"},
      {'Y', "Kamienna Tablica Wiedzy", "RX_USEDPLATEINT", "2"},
      {'Y', "Kamienna Tablica Pos\xB3""a\xF1""ca", "RX_USEDPLATESTAMINA", "10"},
      {'B', "", nullptr, nullptr},
      {'Y', "Kamienna Tablica Szermierza", "RX_USED_1H", "1"},
      {'Y', "Kamienna Tablica W\xB3\xF3""cznika", "RX_USED_2H", "1"},
      {'Y', "Kamienna Tablica \xA3ucznika", "RX_USED_BOW", "1"},
      {'Y', "Kamienna Tablica Kusznika", "RX_USED_CB", "1"},
      {'H', "Kamienne Tablice Druida (U\xBFyte)", nullptr, nullptr},
      {'W', "Kamienna Tablica Magii", "RX_STAT_DRUIDPLATE_01_USED", nullptr},
      {'W', "Kamienna Tablica Mocy", "RX_STAT_DRUIDPLATE_02_USED", nullptr},
      {'W', "Kamienna Tablica Ochrony", "RX_STAT_DRUIDPLATE_03_USED", nullptr},
      {'H', "Staro\xBFytne Demoniczne Tablice (U\xBFyte)", nullptr, nullptr},
      {'W', "@RX_STR_STAT_DEMONTABLETS_01", "RX_DEMONTABLETUSED[1]", nullptr},
      {'W', "@RX_STR_STAT_DEMONTABLETS_02", "RX_DEMONTABLETUSED[2]", nullptr},
      {'W', "@RX_STR_STAT_DEMONTABLETS_03", "RX_DEMONTABLETUSED[3]", nullptr},
      {'W', "@RX_STR_STAT_DEMONTABLETS_04", "RX_DEMONTABLETUSED[4]", nullptr},
      {'W', "@RX_STR_STAT_DEMONTABLETS_05", "RX_DEMONTABLETUSED[5]", nullptr},
      {'W', "@RX_STR_STAT_DEMONTABLETS_06", "RX_DEMONTABLETUSED[6]", nullptr},
      {'H', "U\xAFYTE PRZEDMIOTY", nullptr, nullptr},
      {'C', "Esencja lecznicza", "RX_USEDHEALTH1", nullptr},
      {'C', "Ekstrakt leczniczy", "RX_USEDHEALTH2", nullptr},
      {'C', "Eliksir leczniczy", "RX_USEDHEALTH3", nullptr},
      {'C', "Esencja many", "RX_USEDMANA1", nullptr},
      {'C', "Ekstrakt many", "RX_USEDMANA2", nullptr},
      {'C', "Eliksir many", "RX_USEDMANA3", nullptr},
      {'C', "Mikstura wytrzyma\xB3o\x9C""ci", "RX_USEDUSUALSTAMINA", nullptr},
      {'C', "Eliksir z \xBF\xB9""de\xB3 krwiopijcy", "RX_USED_STINGPOTIONHEALTH", nullptr},
      {'C', "Mikstura Amun-Su", "RX_USEDAMUSSU", nullptr},
      {'C', "Mikstura Baala Tyona", "RX_USEIDOLTION", nullptr},
      {'C', "Orkowa Mikstura", "RX_USED_ORC", nullptr},
      {'C', "Mikstura przywr\xF3""cenia umys\xB3u", "RX_USE_ITPO_ADDON_GEIST_02", nullptr},
      {'C', "Rado\x9C\xE6 Nekromanty", "RX_USE_ITPO_NECROM_POTION_01", nullptr},
      {'C', "Ciemna M\xB9""dro\x9C\xE6", "RX_USE_ITPO_DEMON_POTION", nullptr},
      {'C', "Fa\xB3szywy koktajl", "RX_USE_ITPO_DEMON_POTION_BAD", nullptr},
      {'C', "Oddech \x9Cmierci", "RX_USE_ITPO_BREATH_OF_DEATH", nullptr},
      {'C', "Krew demona", "RX_USE_ITPO_DEMONBLOOD", nullptr},
      {'C', "Mikstura 'Mroczna Dusza'", "RX_USE_ITPO_SOULPOTION", nullptr},
      {'C', "Mikstura 'M\xB9""dro\x9C\xE6 Smoka'", "RX_USE_ITPO_DRAGONMIND_EPIC", nullptr},
      {'C', "Eliksir boskiego umys\xB3u", "RX_USE_ITPO_ANCIENTPOTION", nullptr},
      {'C', "Eliksir \x9Cni\xB9""cego", "RX_USE_ITPO_SLEEPER", nullptr},
      {'C', "Czarna Mg\xB3""a", "RX_USE_ITPO_ELIXIRSHADOW", nullptr},
      {'C', "Os\xB3ona \x9Cmierci", "RX_USE_ITPO_UNDEADSHIELD", nullptr},
      {'C', "Woda Adanosa", "RX_USED_ADANOSWATER", nullptr},
      {'B', "", nullptr, nullptr},
      {'C', "Gulasz Thekli", "RX_USEITFO_XPSTEW", nullptr},
      {'C', "Mikstura z orkowych pomyj", "RX_USED_ORCDRINK", nullptr},
      {'C', "Wypalone skr\xEAty", "RX_SMOKECOUNT", nullptr},
      {'C', "Eliksir czystej energii \xBFyciowej", "RX_USED_POPERM_HEALTHINST", nullptr},
      {'C', "Eliksir czystej energii magicznej", "RX_USED_POPERM_MANAINST", nullptr},
      {'C', "Eliksir czystej regeneracji", "RX_USED_POPERM_CLEARHEALTH", nullptr},
      {'C', "Mikstura Trolla", "RX_USED_POPERM_TROLL", nullptr},
      {'C', "Embarla Firgasto", "RX_USED_POPERM_EMGASTRO", nullptr},
      {'C', "P\xB3omie\xF1 Eligora", "RX_USED_POPERM_ELIGOR", nullptr},
      {'C', "Lodowa ochrona", "RX_USED_POPERM_ICE", nullptr},
      {'C', "Eliksir pot\xEAgi", "RX_USED_POPERM_POWER", nullptr},
      {'C', "Eliksir ochrony przed magi\xB9", "RX_USED_POPERM_MAGDEF", nullptr},
      {'C', "Eliksir ochrony przed ogniem", "RX_USED_POPERM_FIREDEF", nullptr},
      {'C', "Eliksir nie\x9Cmiertelno\x9C""ci", "RX_USE_ITPO_XMAGICDEF", nullptr},
      {'C', "Wielki eliksir pot\xEAgi", "RX_USE_ITPO_MUD", nullptr},
      }},
    {"Ochrona", "Protection", {
      {'H', "Ochrona", nullptr, nullptr},
      {'E', "ostrza:", "pedge", nullptr},
      {'E', "obuchowe:", "pblunt", nullptr},
      {'E', "k\xB3uj\xB9""ce:", "ppoint", nullptr},
      {'E', "ogie\xF1:", "pfire", nullptr},
      {'E', "Magia:", "pmagic", nullptr},
      {'W', "Unik (%):", "RX_DODGECHANGE", nullptr},
      {'H', "Odporno\x9C""ci", nullptr, nullptr},
      {'S', "Odporno\x9C\xE6 na gor\xB9""co:", "SSTATUSHEAT", nullptr},
      {'S', "Odporno\x9C\xE6 na zimno:", "SSTATUSCOLD", nullptr},
      {'S', "Odporno\x9C\xE6 na trucizn\xEA (poziom):", "SSTATUSPOISON", nullptr},
      {'B', "", nullptr, nullptr},
      {'S', "przed upadkiem:", "SSTATUSFLY", nullptr},
      }},
    {"Osi\xB9gni\xEA""cia", "Achievements", {
      {'H', "HEROICZNI PRZECIWNICY", nullptr, nullptr},
      {'A', "", "SSTATUSHEROIC_01", nullptr},
      {'A', "", "SSTATUSHEROIC_02", nullptr},
      {'A', "", "SSTATUSHEROIC_03", nullptr},
      {'A', "", "SSTATUSHEROIC_04", nullptr},
      {'A', "", "SSTATUSHEROIC_05", nullptr},
      {'A', "", "SSTATUSHEROIC_06", nullptr},
      {'A', "", "SSTATUSHEROIC_07", nullptr},
      {'A', "", "SSTATUSHEROIC_08", nullptr},
      {'A', "", "SSTATUSHEROIC_09", nullptr},
      {'A', "", "SSTATUSHEROIC_10", nullptr},
      {'A', "", "SSTATUSHEROIC_11", nullptr},
      {'A', "", "SSTATUSHEROIC_12", nullptr},
      {'A', "", "SSTATUSHEROIC_13", nullptr},
      {'A', "", "SSTATUSHEROIC_14", nullptr},
      {'A', "", "SSTATUSHEROIC_15", nullptr},
      {'A', "", "SSTATUSHEROIC_16", nullptr},
      {'A', "", "SSTATUSHEROIC_17", nullptr},
      {'A', "", "SSTATUSHEROIC_18", nullptr},
      {'A', "", "SSTATUSHEROIC_19", nullptr},
      {'A', "", "SSTATUSHEROIC_20", nullptr},
      {'A', "", "SSTATUSHEROIC_21", nullptr},
      {'A', "", "SSTATUSHEROIC_22", nullptr},
      {'A', "", "SSTATUSHEROIC_23", nullptr},
      {'A', "", "SSTATUSHEROIC_24", nullptr},
      {'A', "", "SSTATUSHEROIC_25", nullptr},
      {'A', "", "SSTATUSHEROIC_26", nullptr},
      {'A', "", "SSTATUSHEROIC_27", nullptr},
      {'A', "", "SSTATUSHEROIC_28", nullptr},
      {'A', "", "SSTATUSHEROIC_29", nullptr},
      {'A', "", "SSTATUSHEROIC_30", nullptr},
      {'A', "", "SSTATUSHEROIC_31", nullptr},
      {'A', "", "SSTATUSHEROIC_32", nullptr},
      {'A', "", "SSTATUSHEROIC_33", nullptr},
      {'A', "", "SSTATUSHEROIC_34", nullptr},
      {'A', "", "SSTATUSHEROIC_35", nullptr},
      {'A', "", "SSTATUSHEROIC_36", nullptr},
      {'A', "", "SSTATUSHEROIC_37", nullptr},
      {'A', "", "SSTATUSHEROIC_38", nullptr},
      {'A', "", "SSTATUSHEROIC_39", nullptr},
      {'B', "", nullptr, nullptr},
      {'B', "", nullptr, nullptr},
      {'H', "Zdobyte osi\xB9gni\xEA""cia", nullptr, nullptr},
      {'F', "", "NOSTALGIBONUS", "NAME_ADDON_NOSTALGIEBONUS"},
      {'F', "", "GODBONUS", "NAME_ADDON_GODSBONUS"},
      {'F', "", "WEAPONWIELDBONUS", "NAME_ADDON_WARRIORBONUS"},
      {'F', "", "ALCHEMYBONUS", "NAME_ADDON_TALENTCOUNT_ALCHEMY"},
      {'F', "", "RUNESBONUS", "NAME_ADDON_TALENTCOUNT_RUNE"},
      {'F', "", "SMITHBONUS", "NAME_ADDON_TALENTCOUNT_SMITH"},
      {'F', "", "INNOSBONUS", "NAME_ADDON_INNOSBONUS"},
      {'F', "", "BELIARBONUS", "NAME_ADDON_BELIARBONUS"},
      {'F', "", "CANBEATRODFISTDONE", "NAME_ADDON_STREETFIGHTERBONUS"},
      {'F', "", "PICKPOCKETBONUS", "NAME_ADDON_PICKPOCKETBONUS"},
      {'F', "", "PICKLOCKBONUS", "NAME_ADDON_PICKLOCKBONUS"},
      {'F', "", "TPBONUS", "NAME_ADDON_TPBONUS"},
      {'F', "", "SARGBONUS", "NAME_ADDON_SARGBONUS"},
      {'F', "", "STUNTBONUS_ONCE", "NAME_ADDON_STUNTBONUS"},
      {'F', "", "MEMORYBONUS", "NAME_ADDON_MEMORYBONUS"},
      {'F', "", "BRAVEBONUS", "NAME_ADDON_BRAVEBONUS"},
      {'F', "", "TRADEBONUS", "NAME_ADDON_TRADEBONUS"},
      {'F', "", "OPENCHEST_BIGRUBY", "NAME_ADDON_THIEFBONUS"},
      {'F', "", "KILLERBONUS", "NAME_ADDON_KILLERBONUS"},
      {'F', "", "LOVEBONUS", "NAME_ADDON_LOVEBONUS"},
      {'F', "", "DRUNKBONUS", "NAME_ADDON_DRINKBONUS"},
      {'F', "", "HUNTBONUS", "NAME_ADDON_HUNTBONUS"},
      {'F', "", "SCAREBONUS", "NAME_ADDON_SCAREBONUS"},
      {'F', "", "LUTEBONUS", "NAME_ADDON_MUSICBONUS"},
      {'F', "", "BRUSHBONUS", "NAME_ADDON_CLEARBONUS"},
      {'F', "", "CONCERTBONUS", "NAME_ADDON_CONCERTBONUS"},
      {'F', "", "CONCERTLOABONUS", "NAME_ADDON_CONCERTLOABONUS"},
      {'F', "", "ABIGAILPLAYSONGDONE", "NAME_ADDON_CONCERTKEIRABONUS"},
      {'F', "", "BROOMBONUS", "NAME_ADDON_BROOMBONUS"},
      {'F', "", "RAKEBONUS", "NAME_ADDON_RAKEBONUS"},
      {'F', "", "LOSTVALLEYBONUS", "NAME_ADDON_LOSTVALLEYBONUS"},
      {'F', "", "RX_TREASUREBONUS", "NAME_ADDON_TREASUREBONUS"},
      {'F', "", "WIZARDBONUS", "NAME_ADDON_WIZARDBONUS"},
      {'F', "", "WEALTHBONUS", "NAME_ADDON_WEALTHBONUS"},
      {'F', "", "RHETORIKBONUS", "NAME_ADDON_RHETORIKBONUS"},
      {'F', "", "RX_ACHIEVE_RICHARMOR", "=Biedny arystokrata"},
      {'F', "", "RX_ACHIEVE_BEATSILVIO", "=Zabi\xE6 Sylvio"},
      {'F', "", "LOVEBONUSNADYA", "=Przelecie\xE6 Nadj\xEA"},
      {'F', "", "RX_TREASURECAPITANFOUND", "=Sekret Kapitana Stra\xBFy"},
      {'F', "", "RX_DUNGEONMASTERGOT", "NAME_ADDON_DUNGEONMASTER"},
      {'F', "", "RX_RETURNMARVINSWORDARHIEVE", "RX_STR_ACHIEVEOLDMEMORIES"},
      {'F', "", "RX_AL_DAREFIGHTWINACHIEVE", "RX_STR_ACHIEVEARENADAREFIGHTER"},
      {'F', "", "RX_ARENACOMPLETED", "RX_STR_ACHIEVEARENA"},
      {'F', "", "RX_ACHIEVE_FERNANDOFULL", "RX_STR_ACHIEVEFERNANDOFULL"},
      {'F', "", "RX_VAMPIRE_NOTESECRETFOUND", "RX_STR_ACHIEVEVAMPMAGESECRET"},
      {'F', "", "RX_POCKERARCHIEVEGOT", "RX_STR_ACHIEVEPOCKERGAME"},
      {'F', "", "RX_AW_SECRETSTATUEARCH", "RX_STR_ACHIEVEAW_STATUE"},
      {'F', "", "RX_AW_SECRETCRABS", "RX_STR_ACHIEVEAW_CRABS"},
      {'F', "", "RX_AW_SECRETVIEW", "RX_STR_ACHIEVEAW_VIEWS"},
      {'F', "", "RX_AW_BAMBOOSLICECOUNTER", "RX_STR_ACHIEVEAW_SLICER"},
      {'F', "", "RX_LIGHTHOUSEACHIEVEGOT", "NAME_ADDON_LIGHTHOUSEBONUS"},
      }},
    };
  return tabs;
  }

// what the screen shows: the lines of every tab, filled by setPlayer
struct NbStatLine { std::string label, value, extra; bool header = false; };
static std::vector<std::vector<NbStatLine>> nbStatData;
static int   nbStatTab    = 0;
static float nbStatScroll = 0;
static bool  nbStatDrag   = false;
static float nbStatDragY  = 0, nbStatDragStart = 0;

// NB fix 257: the five shields of the original panel (the tabs of the scripts are joined in groups)
static std::vector<std::vector<NbStatLine>> nbStatGroups;
static int nbStatLevel = 1;
static const std::vector<std::vector<size_t>>& nbStatGroupTabs() {
  // the five pages of the PC panel (nbStatTabs)
  static const std::vector<std::vector<size_t>> g = {{0},{1},{2},{3},{4}};
  return g;
  }

#ifdef OPENGOTHIC_TOUCH_UI
// the art of the panel: the frame of the PC version (android/assets/touch-icons/nbstat_*.png), the shields in two states
struct NbStatArt {
  Tempest::Texture2d frame, slate, banner, shOff[5], shOn[5];
  bool ok = false;
  };
static NbStatArt& nbStatArt() {
  static auto* art = new NbStatArt();   // lives until the end of the process: the device is gone before the statics
  static bool  tried = false;
  if(!tried) {
    tried = true;
    try {
      auto& dev = Resources::device();
      art->frame  = dev.texture(TouchAsset::pixmap("nbstat_frame.png"));
      art->slate  = dev.texture(TouchAsset::pixmap("nbstat_slate.png"));
      art->banner = dev.texture(TouchAsset::pixmap("nbstat_banner.png"));
      for(int i=0; i<5; ++i) {
        art->shOff[i] = dev.texture(TouchAsset::pixmap(("nbstat_sh"+std::to_string(i)+"_off.png").c_str()));
        art->shOn [i] = dev.texture(TouchAsset::pixmap(("nbstat_sh"+std::to_string(i)+"_on.png").c_str()));
        }
      art->ok = true;
      }
    catch(const std::exception& e) {
      Tempest::Log::e("NB panel: the art is missing: ",e.what());
      }
    }
  return *art;
  }
#endif

static constexpr float NbRingAspect = 1071.f/868.f;   // the frame of the PC version
struct NbStatGeom {
  Tempest::Rect ring, cut, content, shield[5];
  Tempest::Point badge;
  int   badgeR = 1;
  int   pitch  = 1;                // a row of the text
  float k      = 1;                // the scale to the screen of the PC version (the frame is 1428x1158 there)
  };
static NbStatGeom nbStatGeom(int W, int H) {
  NbStatGeom g;
  int rh = int(float(H)*0.94f);
  int rw = int(float(rh)*NbRingAspect);
  if(rw>int(float(W)*0.96f)) {
    rw = int(float(W)*0.96f);
    rh = int(float(rw)/NbRingAspect);
    }
  g.ring = Tempest::Rect((W-rw)/2,(H-rh)/2,rw,rh);
  g.k    = float(rh)/1158.f;
  auto fx = [&](float f) { return g.ring.x+int(f*float(rw)); };
  auto fy = [&](float f) { return g.ring.y+int(f*float(rh)); };
  static const float sh[5][4] = {{0.1050f,0.1313f,0.1282f,0.1606f},{0.2675f,0.1313f,0.1296f,0.1606f},{0.4272f,0.1313f,0.1303f,0.1606f},
                                 {0.5917f,0.1313f,0.1296f,0.1606f},{0.7563f,0.1313f,0.1317f,0.1606f}};
  for(int i=0; i<5; ++i)
    g.shield[i] = Tempest::Rect(fx(sh[i][0]),fy(sh[i][1]),int(sh[i][2]*float(rw)),int(sh[i][3]*float(rh)));
  g.cut     = Tempest::Rect(fx(0.0784f),fy(0.2798f),int(0.8375f*float(rw)),int(0.6511f*float(rh)));
  g.content = Tempest::Rect(fx(0.0784f)+int(8.f*g.k),fy(0.2798f)+int(4.f*g.k),int(0.8375f*float(rw))-int(16.f*g.k),int(0.6511f*float(rh))-int(8.f*g.k));
  g.badge   = Tempest::Point(fx(0.9545f),fy(0.0492f));
  g.badgeR  = int(0.0434f*float(rw));
  g.pitch   = std::max(1,int(36.f*g.k));
  return g;
  }

// the height of a line: a header takes two rows (and one more before it), a value one row
static int nbStatLineH(const NbStatLine& l, int pitch, bool first) {
  return l.header ? (first ? 2 : 3)*pitch : pitch;
  }
static int nbStatTotalH(const std::vector<NbStatLine>& lines, int pitch) {
  int h = pitch*3/2;
  for(size_t i=0; i<lines.size(); ++i)
    h += nbStatLineH(lines[i],pitch,i==0);
  return h+pitch;
  }

static float nbStatMaxScroll(const NbStatGeom& g) {
  if(nbStatTab<0 || size_t(nbStatTab)>=nbStatGroups.size())
    return 0;
  return std::max(0.f,float(nbStatTotalH(nbStatGroups[size_t(nbStatTab)],g.pitch)-g.content.h));
  }

/// Polish in the code page of the game (windows-1250): the language setting is not always 2 for a Polish game
static bool nbHasPolishLetters(std::string_view s) {
  static const unsigned char pl[] = {0xB9,0xE6,0xEA,0xB3,0xF1,0xF3,0x9C,0x9F,0xBF,0xA5,0xC6,0xCA,0xA3,0xD1,0xD3,0x8C,0x8F,0xAF};
  for(char ch:s)
    for(auto p:pl)
      if(static_cast<unsigned char>(ch)==p)
        return true;
  return false;
  }

static bool nbStatusPolish = false;

bool GameMenu::isNbStatus() const {
  return hItems[0].name=="NB_STATUS_HDR_CHAR";
  }

void GameMenu::initNbStatus() {
  for(auto& i:hItems)
    i = Item();
  // the mark of the screen; the lines are in nbStatData
  hItems[0].name    = "NB_STATUS_HDR_CHAR";
  hItems[0].handle  = std::make_shared<zenkit::IMenuItem>();
  hItems[0].visible = false;
  nbStatTab    = 0;
  nbStatScroll = 0;
  nbStatDrag   = false;
  nbStatData.clear();
  nbStatGroups.clear();
  }

#ifdef OPENGOTHIC_TOUCH_UI
// the size of a font that gives the width to the sample text
static int nbFitPx(bool big, const char* sample, int targetW) {
  auto f = touchdraw::fontOf(big,100,touchdraw::White);
  return std::max(8,100*targetW/std::max(1,f.textSize(sample).w));
  }

void GameMenu::paintNbStatus(Painter& p) {
  using namespace touchdraw;
  const int W = w();
  const int H = h();
  const auto g = nbStatGeom(W,H);
  auto& art = nbStatArt();

  bar(p,0,0,W,H,Dim);
  if(!art.ok) {
    bar(p,g.ring.x,g.ring.y,g.ring.w,g.ring.h,PanelFill);
    return;
    }

  // the slate of the panel (cut from the PC version), the frame goes over it
  p.setBrush(Brush(art.slate));
  p.drawRect(g.cut.x,g.cut.y,g.cut.w,g.cut.h,0,0,int(art.slate.w()),int(art.slate.h()));

  // the text of the page, cut by the field of the panel
  if(nbStatTab>=0 && size_t(nbStatTab)<nbStatGroups.size()) {
    const auto& lines = nbStatGroups[size_t(nbStatTab)];
    nbStatScroll = std::clamp(nbStatScroll,0.f,nbStatMaxScroll(g));

    // the size of the text like on the PC: "Bonus dosw." is 240 pixels of the frame of 1158
    auto fLabel = fontOf(true,nbFitPx(true,"Bonus do\x9Cw.",int(240.f*g.k)),Cream);
    auto fValue = fontOf(true,fLabel.pixelSize(),Cream);
    auto fHead  = fontOf(true,fLabel.pixelSize(),Gold);
    const int labelRight  = g.ring.x+int(0.450f*float(g.ring.w));
    const int valueCenter = g.ring.x+int(0.618f*float(g.ring.w));
    const int centerX     = g.content.x+g.content.w/2;
    const int dash        = std::max(2,g.pitch/3);

    p.setScissor(g.content.x,g.content.y,g.content.w,g.content.h);
    int yy = g.content.y-int(nbStatScroll)+g.pitch*3/2;
    for(size_t i=0; i<lines.size(); ++i) {
      const auto& l = lines[i];
      const int   lh = nbStatLineH(l,g.pitch,i==0);
      if(l.header)
        yy += i==0 ? 0 : g.pitch;
      const int base = yy+g.pitch/2+fLabel.pixelSize()/3;   // the baseline of the row
      if(yy+lh>=g.content.y && yy<=g.content.y+g.content.h) {
        if(l.header) {
          // the black bar with the arrows (the caps of 152 pixels of the PC screenshot, the middle is stretched)
          const int bh = int(78.f*g.k), bw = int(834.f*g.k), cap = int(152.f*g.k);
          const int bx = centerX-bw/2, by = yy+g.pitch/2-bh/2;
          p.setBrush(Brush(art.banner));
          p.drawRect(bx,by,cap,bh,0,0,152,78);
          p.drawRect(bx+cap,by,bw-2*cap,bh,152,0,60,78);
          p.drawRect(bx+bw-cap,by,cap,bh,212,0,152,78);
          // "- Name -" in the middle, like the headings of the PC
          const std::string t = fit(fHead,l.label,g.content.w-8*dash);
          const int tw = fHead.textSize(t).w;
          fHead.drawText(p,centerX-tw/2,base,t);
          const int dw = fHead.textSize("-").w;
          fHead.drawText(p,centerX-tw/2-dw-dash*2,base,"-");
          fHead.drawText(p,centerX+tw/2+dash*2,base,"-");
          } else
        if(l.value.empty()) {
          const std::string t = fit(fLabel,l.label,g.content.w-g.pitch);
          fLabel.drawText(p,centerX-fLabel.textSize(t).w/2,base,t);
          } else {
          // NB fix 257: a long label is not shortened ("..."): like on the PC it is cut by the edge of the panel
          fLabel.drawText(p,labelRight-fLabel.textSize(l.label).w,base,l.label);
          const std::string v = fit(fValue,l.value,int(2.f*float(g.content.x+g.content.w-valueCenter)));
          fValue.drawText(p,valueCenter-fValue.textSize(v).w/2,base,v);
          if(!l.extra.empty())
            fValue.drawText(p,valueCenter+int(78.f*g.k),base,fit(fValue,l.extra,int(200.f*g.k)));
          }
        }
      yy += lh;
      }
    p.setScissor(-x(),-y(),owner.w(),owner.h());

    const float maxS = nbStatMaxScroll(g);
    if(maxS>0) {
      const int bw = std::max(3,int(5.f*g.k));
      const int bh = std::max(bw*4,int(float(g.content.h)*float(g.content.h)/(float(g.content.h)+maxS)));
      const int by = g.content.y+int(float(g.content.h-bh)*nbStatScroll/maxS);
      bar(p,g.content.x+g.content.w-bw-2,by,bw,bh,Gold);
      }
    }

  // the frame with the dragons
  p.setBrush(Brush(art.frame));
  p.drawRect(g.ring.x,g.ring.y,g.ring.w,g.ring.h,0,0,int(art.frame.w()),int(art.frame.h()));

  // the shields
  for(int i=0; i<5; ++i) {
    const auto& tex = i==nbStatTab ? art.shOn[i] : art.shOff[i];
    p.setBrush(Brush(tex));
    p.drawRect(g.shield[i].x,g.shield[i].y,g.shield[i].w,g.shield[i].h,0,0,int(tex.w()),int(tex.h()));
    }

  // the level in the badge
  {
    // the size from "31" of the PC, a little smaller (the digits of 39 are wider than "1"), and never wider than the badge
    const std::string t = std::to_string(nbStatLevel);
    auto fLvl = fontOf(true,nbFitPx(true,"31",int(56.f*g.k))*85/100,Gold);
    if(fLvl.textSize(t).w>int(62.f*g.k))
      fLvl = fontOf(true,fLvl.pixelSize()*int(62.f*g.k)/std::max(1,fLvl.textSize(t).w),Gold);
    fLvl.drawText(p,g.badge.x-fLvl.textSize(t).w/2,g.badge.y+fLvl.pixelSize()/3,t);
    }
  }
#endif


static std::string nbScriptText(std::string_view name, std::string_view fallback) {
  static std::unordered_map<std::string,std::string> cache;
  static int32_t cacheLang = -1;

  auto lang = Gothic::inst().settingsGetI("GAME","language");
  if(lang!=cacheLang) {
    cache.clear();
    cacheLang = lang;
    }
  std::string key(name);
  if(auto it = cache.find(key); it!=cache.end())
    return it->second.empty() ? std::string(fallback) : it->second;

  if(auto* w = Gothic::inst().world()) {
    if(auto* sym = w->script().findSymbol(name); sym!=nullptr && sym->type()==zenkit::DaedalusDataType::STRING) {
      cache[key] = sym->get_string();
      return cache[key].empty() ? std::string(fallback) : cache[key];
      }
    }

  // the whole list at once: the scripts of the game are big
  try {
    auto sc = Gothic::inst().loadScript(Gothic::inst().defaultGameDatFile(), ScriptLang(lang));
    auto take = [&](const std::string& n) {
      auto* sym = sc.find_symbol_by_name(n);
      cache[n] = (sym!=nullptr && sym->type()==zenkit::DaedalusDataType::STRING) ? sym->get_string() : std::string();
      };
    for(auto& o:NbOptions::shown)
      take(std::string("RX_MENU_TITLE_STR_")+o.name);
    for(int i=0; i<5; ++i)
      take("RX_MENU_CAT_TITLE_"+std::to_string(i));
    take("RX_MENU_TOGGLE_ON");
    take("RX_MENU_TOGGLE_OFF");
    take("RX_MENU_SETTINGS_TITLE");
    }
  catch(...) {
    Tempest::Log::e("NB menu: cannot read the texts of the game scripts");
    }
  if(cache.find(key)==cache.end())
    cache[key] = std::string();
  return cache[key].empty() ? std::string(fallback) : cache[key];
  }

void GameMenu::initItems() {
  for(int i=0; i<zenkit::IMenu::item_count; ++i){
    if(menu->items[i].empty())
      continue;

    hItems[i].name = menu->items[i];

    auto* menuItemSymbol = vm->find_symbol_by_name(hItems[i].name);
    if (menuItemSymbol != nullptr) {
      hItems[i].handle = vm->init_instance<zenkit::IMenuItem>(menuItemSymbol);
      } else {
      Tempest::Log::e("Cannot initialize menu item ", hItems[i].name, ": Symbol not found.");
      hItems[i].handle = std::make_shared<zenkit::IMenuItem>();
      }

    hItems[i].img = Resources::loadTexture(hItems[i].handle->backpic);

    if(hItems[i].handle->type==zenkit::MenuItemType::LISTBOX) {
      hItems[i].visible = false;
      }
    updateItem(hItems[i]);
    }

  nbLogMenu = vm->find_symbol_by_name("MENU_OPT_CONTROLS_NEWOPTIONS")!=nullptr;

  // Returning New Balance: "Ustawienia gry" (MENU_OPT_CONTROLS_NEWOPTIONS) is an empty page in MENU.DAT,
  // its Union plugin fills it. Here: the switches of the plugin that the scripts read (Menu_ReadInt).
  if(vm->find_symbol_by_name("MENU_OPT_CONTROLS_NEWOPTIONS")!=nullptr &&
     menu->items[0]=="MENU_ITEM_CHG_EXTKEYS_HEADLINE" && menu->items[1]=="MENU_ITEM_KEY_STAMINA" &&
     menu->items[2].empty()) {   // NB fix 108: MENU_OPT_CONTROLS_EXTKEYS starts with the same two items
    NbOptions::ensureDefaults();
    for(auto& i:hItems)
      i = Item();

    const std::string off = nbScriptText("RX_MENU_TOGGLE_OFF","nie");
    const std::string on  = nbScriptText("RX_MENU_TOGGLE_ON", "tak");
    int n = 0;
    for(auto& o:NbOptions::shown) {
      if(n>=int(zenkit::IMenu::item_count))
        break;
      auto h = std::make_shared<zenkit::IMenuItem>();
      h->type    = zenkit::MenuItemType::CHOICEBOX;
      h->text[0] = o.choices!=nullptr ? std::string(o.choices) : off + "|" + on;   // NB fix 109
      h->text[1] = nbScriptText(std::string("RX_MENU_TITLE_STR_")+o.name, o.label!=nullptr ? o.label : o.key);
      h->on_chg_set_option_section = o.section;
      h->on_chg_set_option         = o.key;
      h->flags   = zenkit::MenuItemFlag::SELECTABLE;
      h->pos_x   = 500;
      h->pos_y   = 1000 + n*350;
      h->dim_x   = 7000;
      h->dim_y   = 300;
      h->fontname = "FONT_OLD_10_WHITE.TGA";

      auto& it  = hItems[n];
      it.name   = std::string("NB_OPTION_")+o.name;
      it.handle = std::move(h);
      it.visible = true;
      updateItem(it);
      ++n;
      }
    }
  }

#ifdef OPENGOTHIC_TOUCH_UI
std::string GameMenu::touchRowLabel(uint32_t index, uint32_t controlId) const {
  const auto& item    = hItems[index];
  const auto& control = hItems[controlId];
  const bool  choiceRow = control.handle->type==zenkit::MenuItemType::CHOICEBOX;

  std::string label = item.handle->text[0];
  if(choiceRow && controlId==index) {
    const auto sep = label.find('#');
    label = sep==std::string::npos ? control.handle->text[1] : label.substr(0,sep);
    }
  if(label.empty()) {
    // scripts often place the label in a separate, non-selectable TEXT item
    int best = 8193;
    for(const auto& candidate:hItems) {
      if(!candidate.handle || !candidate.visible || candidate.handle->type!=zenkit::MenuItemType::TEXT ||
         candidate.handle->text[0].empty() || candidate.handle->pos_x>=control.handle->pos_x)
        continue;
      const int distance = std::abs(candidate.handle->pos_y-control.handle->pos_y);
      if(distance<best && distance<350) {
        best  = distance;
        label = candidate.handle->text[0];
        }
      }
    }
  if(control.handle->type==zenkit::MenuItemType::INPUT && label.empty())
    label = "---";
  return label;
  }

namespace {
// Layout of the touch list, in fractions of the menu size
constexpr float TouchLeft       = 0.035f;
constexpr float TouchRight      = 0.965f;
constexpr float TouchTop        = 0.20f;
constexpr float TouchBottom     = 0.902f;
constexpr float TouchRowHeight  = 0.070f;   // NB fix 325: ten rows (the pages of the difficulty have eight options, "Next" and "Back")
constexpr int   TouchRows       = 10;
constexpr float TouchLabelX     = 0.10f;
constexpr float TouchControlX   = 0.49f; // sliders react to touches on the right of it
constexpr float TouchSliderX    = 0.69f;   // NB fix 326: the controls are on the right side
constexpr float TouchSliderW    = 0.22f;
constexpr float TouchChoiceMid  = 0.82f; // a tap on the left of it selects the previous value
}

// Label and value of a row are separate items, linked through the EFFECTS flag
uint32_t GameMenu::touchControl(uint32_t row) const {
  uint32_t at = row;
  for(unsigned n=0; n<zenkit::IMenu::item_count; ++n) {
    const auto& h = hItems[at].handle;
    if(!h)
      return row;
    if(h->type==zenkit::MenuItemType::SLIDER || h->type==zenkit::MenuItemType::CHOICEBOX ||
       h->type==zenkit::MenuItemType::INPUT)
      return at;
    if(!(h->flags & zenkit::MenuItemFlag::EFFECTS))
      return row;
    do {
      at = (at+1)%zenkit::IMenu::item_count;
      } while(at!=row && !isEnabled(hItems[at].handle));
    if(at==row)
      return row;
    }
  return row;
  }

std::vector<uint32_t> GameMenu::touchRows() const {
  std::vector<uint32_t> rows;
  for(uint32_t i=0; i<zenkit::IMenu::item_count; ++i) {
    const auto& item = hItems[i];
    if(!item.visible || (!isSelectable(item.handle) && !isHorSelectable(item.handle)))
      continue;
    if(embedded) {
      bool back = false;
      for(size_t a=0; a<zenkit::IMenuItem::select_action_count; ++a)
        back = back || item.handle->on_sel_action[a]==int(zenkit::MenuItemSelectAction::BACK);
      if(back)
        continue;
      }

    bool paired = false;
    for(auto prev:rows) {
      if(touchControl(prev)==i)
        paired = true;
      }
    if(!paired)
      rows.push_back(i);
    }
  return rows;
  }

int GameMenu::touchRowAt(float px, float py) const {
  if(!embedded && isButtonList()) {
    const auto m = mainRows();
    if(px<float(w())*0.04f || px>float(w())*0.34f)
      return -1;
    for(size_t i=size_t(touch.offset); i<m.rows.size(); ++i) {
      const int top = m.y0+m.top[i]-m.top[size_t(touch.offset)];
      if(py>=float(top) && py<float(top+m.rowH))
        return int(m.rows[i]);
      }
    return -1;
    }
  if(embedded) {
    const auto g = panelGeom();
    if(px<0 || px>float(w()) || py<float(g.rowsTop) || py>=float(g.rowsTop+g.rowH*g.visible))
      return -1;
    const auto rows = touchRows();
    const int  n    = touch.offset+int((py-float(g.rowsTop)+touch.frac)/float(g.rowH));
    return n>=0 && size_t(n)<rows.size() ? int(rows[size_t(n)]) : -1;
    }
  if(px<float(w())*TouchLeft || px>float(w())*TouchRight ||
     py<float(h())*TouchTop  || py>=float(h())*TouchBottom)
    return -1;

  const auto rows = touchRows();
  const int  n    = touch.offset+int((py/float(h())-TouchTop)/TouchRowHeight);
  return n>=0 && size_t(n)<rows.size() ? int(rows[size_t(n)]) : -1;
  }

void GameMenu::textKey(const Tempest::KeyEvent& e) {
  if(saves==nullptr)
    return;
  saves->key(e);
  update();
  }

bool GameMenu::closeInner() {
  if(saves==nullptr)
    return false;
  const bool closed = saves->cancel();
  update();
  return closed;
  }

/// what the screen of the saves has asked for: the menu is the last thing that is touched, it can be gone after this
void GameMenu::finishSaves() {
  if(saves==nullptr)
    return;
  switch(saves->takeResult()) {
    case SaveScreen::Result::None:
      break;
    case SaveScreen::Result::Back:
      owner.popMenu();
      break;
    case SaveScreen::Result::Close:
      owner.closeAll();
      break;
    }
  }

/// phase: 0 - down, 1 - move, 2 - up, 3 - cancel
void GameMenu::mobileTouch(float px, float py, int phase) {
  if(isNbStatus()) {
    const auto g = nbStatGeom(w(),h());
    if(phase==0) {
      nbStatDrag      = g.content.contains(int(px),int(py));
      nbStatDragY     = py;
      nbStatDragStart = nbStatScroll;
      } else
    if(nbStatDrag && phase==1) {
      nbStatScroll = std::clamp(nbStatDragStart+(nbStatDragY-py),0.f,nbStatMaxScroll(g));
      update();
      } else
    if(phase>=2) {
      nbStatDrag = false;
      }
    return;
    }
  if(optView.host) {
    optionsTouch(px,py,phase);
    return;
    }
  if(saves!=nullptr) {
    saves->touch(px,py,phase,w(),h());
    update();
    return;
    }
  if(touch.log) {
    mobileLogTouch(px,py,phase);
    return;
    }
  if(phase==3 || !isTouchMenu() || ctrlInput!=nullptr) {
    touch.slider   = -1;
    touch.dragging = false;
    touch.consumed = false;
    return;
    }

  if(phase==0) {
    touch.slider   = -1;
    touch.consumed = false;
    touch.dragging = false;
    touch.startX   = px;
    touch.startY   = py;
    touch.scrolling = false;
    if(embedded)
      touch.scrollStart = float(touch.offset*panelGeom().rowH)+touch.frac;   // NB fix 323

    const int row = touchRowAt(px,py);
    if(row<0 || !isEnabled(hItems[row].handle) || px<(embedded ? float(panelGeom().trackX0)-float(h())*0.04f : float(w())*TouchControlX))
      return;
    const auto id = touchControl(uint32_t(row));
    auto&      h  = hItems[id].handle;
    if(h->type!=zenkit::MenuItemType::SLIDER || h->on_chg_set_option.empty())
      return;
    touch.slider  = int(id);
    touch.preview = Gothic::settingsGetF(h->on_chg_set_option_section,h->on_chg_set_option);
    setSelection(row);
    return;
    }

  // NB fix 323: a vertical swipe in the panel drags the list with the finger (by pixels, not by two rows after the release)
  if(embedded && touch.list) {
    const float ddy = py-touch.startY;
    if(!touch.scrolling && std::abs(ddy)>float(h())*0.025f && std::abs(ddy)>std::abs(px-touch.startX)) {
      touch.scrolling = true;
      touch.slider    = -1;
      touch.dragging  = false;
      }
    if(touch.scrolling) {
      const auto  g    = panelGeom();
      const int   rows = int(touchRows().size());
      const float top  = float(std::max(0,rows-g.visible)*g.rowH);
      const float at   = std::clamp(touch.scrollStart-ddy,0.f,top);
      touch.offset = int(at/float(g.rowH));
      touch.frac   = at-float(touch.offset*g.rowH);
      touch.consumed = true;   // not a tap, no scroll by two rows at the release
      update();
      if(phase==2)
        touch.scrolling = false;
      return;
      }
    }

  if(touch.slider<0)
    return;

  // vertical swipes scroll the list, they must not change the slider
  const float dx = std::abs(px-touch.startX);
  const float dy = std::abs(py-touch.startY);
  if(!touch.dragging && dy>float(h())*0.035f && dy>dx) {
    touch.slider = -1;
    return;
    }
  if(dx>float(h())*0.02f && dx>dy*1.25f)
    touch.dragging = true;
  if(touch.dragging || phase==2) {
    if(embedded) {
      const auto g = panelGeom();
      touch.preview = std::clamp((px-float(g.trackX0))/float(std::max(1,g.trackX1-g.trackX0)),0.f,1.f);
      } else {
      touch.preview = std::clamp((px/float(w())-TouchSliderX)/TouchSliderW,0.f,1.f);
      }
    }
  update();

  if(phase==2) {
    touch.consumed = true;
    auto& item = hItems[touch.slider];
    Gothic::settingsSetF(item.handle->on_chg_set_option_section,item.handle->on_chg_set_option,touch.preview);
    updateItem(item);
    touch.slider   = -1;
    touch.dragging = false;
    }
  }

void GameMenu::mobileScroll(float dy) {
  if(touch.log || saves!=nullptr)
    return;
  if(optView.host) {
    if(optView.pane!=nullptr)
      optView.pane->mobileScroll(dy);
    return;
    }
  if(touch.consumed || ctrlInput!=nullptr)
    return;
  if(!touch.list) {
    onKeyboard(dy<0 ? KeyCodec::Back : KeyCodec::Forward);
    return;
    }
  const int rows = int(touchRows().size());
  const int vis  = visibleRows();
  touch.offset = std::clamp(touch.offset+(dy<0 ? 2 : -2),0,std::max(0,rows-vis));
  update();
  }

void GameMenu::mobileTap(float px, float py) {
  if(isNbStatus()) {
    const auto g = nbStatGeom(w(),h());
    for(int t=0; t<5; ++t) {
      if(!g.shield[t].contains(int(px),int(py)))
        continue;
      if(t!=nbStatTab) {
        nbStatTab    = t;
        nbStatScroll = 0;
        Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_BROWSE"));
        update();
        }
      break;
      }
    return;
    }
  if(optView.host) {
    optionsTap(px,py);
    return;
    }
  if(saves!=nullptr) {
    saves->tap(px,py,w(),h());
    update();
    finishSaves();
    return;
    }
  if(touch.log) {
    mobileLogTap(px,py);
    return;
    }
  if(!isTouchMenu() || ctrlInput!=nullptr || touch.consumed)
    return;

  const int row = touchRowAt(px,py);
  if(row<0 || !isEnabled(hItems[row].handle))
    return;
  setSelection(row);

  const auto id      = touchControl(uint32_t(row));
  auto&      control = hItems[id];
  if(control.handle->type==zenkit::MenuItemType::SLIDER)
    return;
  if(control.handle->type==zenkit::MenuItemType::CHOICEBOX) {
    const float mid = embedded ? float(panelGeom().valueR)-float(w())*0.12f : float(w())*TouchChoiceMid;
    int         dir = px<mid ? -1 : 1;
    if(strEnumSize(control.handle->text[0])==2) {
      // a switch (Yes/No): a tap changes it, whatever the place
      const bool on = Gothic::settingsGetI(control.handle->on_chg_set_option_section,control.handle->on_chg_set_option)!=0;
      dir = on ? -1 : 1;
      }
    exec(hItems[row],dir,dir<0 ? KeyCodec::Left : KeyCodec::Right);
    } else {
    onKeyboard(KeyCodec::ActionGeneric);
    }
  }

namespace {
const Color Gold     (0.82f,0.66f,0.34f,0.95f);
const Color GoldSoft (0.82f,0.66f,0.34f,0.55f);
const Color Hairline (0.60f,0.64f,0.70f,0.28f);

void touchBar(Painter& p, int x0, int y, int x1, int th, const Color& c) {
  if(x1<=x0)
    return;
  p.setBrush(Brush(c));
  p.drawRect(x0,y-th/2,x1-x0,th);
  }

void touchDiamond(Painter& p, float cx, float cy, float r, const Color& c) {
  p.setBrush(Brush(c));
  p.drawTriangle(cx-r,cy,0.f,0.f, cx,cy-r,0.f,0.f, cx+r,cy,0.f,0.f);
  p.drawTriangle(cx-r,cy,0.f,0.f, cx+r,cy,0.f,0.f, cx,cy+r,0.f,0.f);
  }

/// A line with a diamond in the middle
void touchDivider(Painter& p, int x0, int x1, int y, float ms, const Color& c, float diamond) {
  const int   cx  = (x0+x1)/2;
  const float r   = diamond*ms;
  const int   gap = int(r*2.2f);
  const int   th  = std::max(1,int(ms*1.2f));
  touchBar(p,x0,y,cx-gap,th,c);
  touchBar(p,cx+gap,y,x1,th,c);
  touchDiamond(p,float(cx),float(y),r,c);
  }

void touchStroke(Painter& p, float x0, float y0, float x1, float y1, float thickness, const Color& c) {
  const float dx  = x1-x0;
  const float dy  = y1-y0;
  const float len = std::max(0.001f,std::sqrt(dx*dx+dy*dy));
  const float nx  = -dy/len*thickness/2;
  const float ny  =  dx/len*thickness/2;
  p.setBrush(Brush(c));
  p.drawTriangle(x0+nx,y0+ny,0.f,0.f, x0-nx,y0-ny,0.f,0.f, x1+nx,y1+ny,0.f,0.f);
  p.drawTriangle(x1+nx,y1+ny,0.f,0.f, x0-nx,y0-ny,0.f,0.f, x1-nx,y1-ny,0.f,0.f);
  }

void touchFrame(Painter& p, int x, int y, int w, int h, int th, const Color& border, const Color& body) {
  p.setBrush(Brush(border));
  p.drawRect(x,y,w,h);
  p.setBrush(Brush(body));
  p.drawRect(x+th,y+th,w-2*th,h-2*th);
  }
}

void GameMenu::paintTouch(Painter& p) {
  if(isButtonList()) {
    paintMainList(p);
    return;
    }
  const auto rows = touchRows();
  touch.offset = std::clamp(touch.offset,0,std::max(0,int(rows.size())-TouchRows));

  const float ms    = std::min(float(w())/1000.f,float(h())/540.f)*Gothic::interfaceScale(this);
  const int   W     = w();
  const int   H     = h();
  const int   left  = int(float(W)*TouchLabelX);
  const int   rowH  = int(float(H)*TouchRowHeight);
  const int   midX  = W/2;

  // the screen is darkened under the text
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.42f)));
  p.drawRect(0,0,W,H);

  // rows with a value (slider, choice) are options, the rest is a list of buttons
  auto isValued = [&](uint32_t index) {
    const auto id = touchControl(index);
    const auto t  = hItems[id].handle->type;
    return t==zenkit::MenuItemType::SLIDER || t==zenkit::MenuItemType::CHOICEBOX ||
           (t==zenkit::MenuItemType::INPUT && hItems[id].handle->on_chg_set_option_section=="KEYS");
    };
  bool options = false;
  for(auto r:rows)
    options = options || isValued(r);

  // title: the heading of the menu, or the game
  std::string heading;
  {
    int best = 1800;
    for(const auto& candidate:hItems) {
      if(!candidate.handle || !candidate.visible || candidate.handle->type!=zenkit::MenuItemType::TEXT ||
         candidate.handle->text[0].empty() || isSelectable(candidate.handle) || candidate.handle->pos_y>=best)
        continue;
      best    = candidate.handle->pos_y;
      heading = candidate.handle->text[0];
      }
    if(heading.empty() || !options)
      heading = Gothic::inst().version().game==2 ? "GOTHIC II" : "GOTHIC";
  }

  auto title = Resources::font(Resources::FontType::Normal,ms*1.25f);
  title.drawText(p,midX-title.textSize(heading).w/2,int(float(H)*0.125f),heading);
  touchDivider(p,int(float(W)*0.28f),int(float(W)*0.72f),int(float(H)*0.155f),ms,Gold,5.f);

  for(int row=0; row<TouchRows && size_t(touch.offset+row)<rows.size(); ++row) {
    const uint32_t index     = rows[size_t(touch.offset+row)];
    const uint32_t controlId = touchControl(index);
    auto&          item      = hItems[index];
    auto&          control   = hItems[controlId];

    const bool selected = &item==selectedItem();
    auto type = !isEnabled(item.handle) ? Resources::FontType::Disabled :
                (selected ? Resources::FontType::Hi : Resources::FontType::Normal);
    auto font = Resources::font(item.handle->fontname,type,ms*(options ? 0.80f : 1.15f));

    const int  yy        = int(float(H)*(TouchTop+float(row)*TouchRowHeight));
    const int  yc        = yy+rowH/2;
    const int  yText     = yc+font.pixelSize()/2;
    const bool sliderRow = control.handle->type==zenkit::MenuItemType::SLIDER;
    const bool choiceRow = control.handle->type==zenkit::MenuItemType::CHOICEBOX;
    const bool keysRow   = control.handle->type==zenkit::MenuItemType::INPUT &&
                           control.handle->on_chg_set_option_section=="KEYS";

    const std::string label = touchRowLabel(index,controlId);

    const bool hasValue = sliderRow || choiceRow || keysRow;
    if(!hasValue) {
      // a button: centered, the selected one is framed with ornaments
      const int tw = font.textSize(label).w;
      font.drawText(p,midX-tw/2,yText,label);
      if(selected && isEnabled(item.handle)) {
        const int   th  = std::max(2,int(ms*1.6f));
        const int   gap = int(24*ms);
        const int   len = int(float(W)*(options ? 0.07f : 0.09f));
        const float r   = 5.f*ms;
        touchBar(p,midX-tw/2-gap-len,yc,midX-tw/2-gap,th,Gold);
        touchBar(p,midX+tw/2+gap,yc,midX+tw/2+gap+len,th,Gold);
        touchDiamond(p,float(midX-tw/2-gap),float(yc),r,Gold);
        touchDiamond(p,float(midX+tw/2+gap),float(yc),r,Gold);
        }
      if(!options && row+1<TouchRows && size_t(touch.offset+row+1)<rows.size())
        touchDivider(p,int(float(W)*0.37f),int(float(W)*0.63f),yy+rowH,ms,Hairline,3.f);
      continue;
      }

    // values of the options; NB fix 326: all the controls sit on the right side, a switch has its own place at the edge
    const int x1 = int(float(W)*TouchSliderX);
    const int ww = int(float(W)*TouchSliderW);
    const int xR = x1+ww+int(6*ms);

    bool      toggle = false;
    int       swW    = int(float(W)*0.105f);
    if(choiceRow && strEnumSize(control.handle->text[0])==2) {
      // the switch is as wide as its longer name needs; long names ("Statyczna (zwykła)") make a box with arrows, like the lists
      int widest = 0;
      std::vector<char> name;
      for(int k=0; k<2; ++k) {
        strEnum(control.handle->text[0],k,name);
        widest = std::max(widest,font.textSize(name.data()).w);
        }
      swW    = std::max(swW,2*(widest+int(16*ms)));
      toggle = swW<=int(float(W)*0.17f);
      }
    const int swX      = xR-swW;
    // a box with arrows is as wide as its longest name needs (not wider than a quarter of the screen)
    int boxW = ww+int(12*ms);
    if(choiceRow && !toggle) {
      int widest = 0;
      std::vector<char> name;
      const int cnt = std::min(64,int(strEnumSize(control.handle->text[0])));
      for(int k=0; k<cnt; ++k) {
        strEnum(control.handle->text[0],k,name);
        widest = std::max(widest,font.textSize(name.data()).w);
        }
      boxW = std::clamp(widest+int(120*ms),int(float(W)*0.13f),int(float(W)*0.28f));
      }
    const int ctrlLeft = toggle ? swX : (choiceRow ? xR-boxW : x1);

    // the label ends where the control begins; a long one is made smaller, then it takes two lines (that fit in the row)
    {
      const float base   = ms*(options ? 0.80f : 1.15f);
      const int   availW = std::max(40,ctrlLeft-int(24*ms)-left);
      auto        lf     = font;
      lf.setScale(base);
      const int   tw     = lf.textSize(label).w;
      if(tw<=availW) {
        lf.drawText(p,left,yc+lf.pixelSize()/2,label);
        } else
      if(float(availW)/float(tw)>=0.74f) {
        lf.setScale(base*float(availW)/float(tw));
        lf.drawText(p,left,yc+lf.pixelSize()/2,label);
        } else {
        std::string l1, l2;
        float       k = 0.74f;
        for(; k>=0.40f; k-=0.03f) {
          lf.setScale(base*k);
          l1.clear();
          l2.clear();
          size_t at = 0;
          while(at<=label.size()) {
            size_t end = label.find(' ',at);
            if(end==std::string::npos)
              end = label.size();
            const std::string word = label.substr(at,end-at);
            if(l2.empty()) {
              const std::string t = l1.empty() ? word : l1+" "+word;
              if(l1.empty() || lf.textSize(t).w<=availW)
                l1 = t; else
                l2 = word;
              } else {
              l2 += " "+word;
              }
            at = end+1;
            }
          if(lf.textSize(l1).w<=availW && lf.textSize(l2).w<=availW && lf.pixelSize()*2<=rowH-int(ms))
            break;
          }
        const int ph = lf.pixelSize();
        if(l2.empty()) {
          lf.drawText(p,left,yc+ph/2,l1);
          } else {
          const int y1 = yc-ph/2-int(1*ms);
          const int y2 = yc+ph/2+int(1*ms);
          lf.drawText(p,left,y1+ph/2,l1);
          lf.drawText(p,left,y2+ph/2,l2);
          }
        }
    }
    if(sliderRow) {
      const float value = int(controlId)==touch.slider ? touch.preview :
        Gothic::settingsGetF(control.handle->on_chg_set_option_section,control.handle->on_chg_set_option);
      const float v     = std::clamp(value,0.f,1.f);
      const int   th    = std::max(5,int(7*ms));
      p.setBrush(Brush(Color(0.02f,0.03f,0.05f,0.90f)));
      p.drawRect(x1,yc-th/2-1,ww,th+2);
      p.setBrush(Brush(Gold));
      p.drawRect(x1,yc-th/2,int(float(ww)*v),th);
      touchDiamond(p,float(x1)+float(ww)*v,float(yc),11.f*ms,Color(0.98f,0.86f,0.50f,1.f));
      } else
    if(keysRow) {
      auto value = KeyCodec::keysStr(Gothic::settingsGetS(control.handle->on_chg_set_option_section,
                                                          control.handle->on_chg_set_option));
      font.drawText(p,std::max(ctrlLeft-int(float(W)*0.12f),std::min(x1,xR-font.textSize(value).w)),yText,value);
      } else
    if(choiceRow) {
      getText(control,textBuf);
      const std::string value = textBuf.data();
      const int         th    = std::max(2,int(2*ms));
      if(toggle) {
        // NB fix 326: a switch: a plate with a sliding block; the block covers one half, the name is in the other one
        const bool on   = Gothic::settingsGetI(control.handle->on_chg_set_option_section,control.handle->on_chg_set_option)!=0;
        const int  ph   = int(float(rowH)*0.52f);
        const int  pad  = th+int(2*ms);
        const int  kw   = swW/2-pad;
        const int  kx   = on ? swX+swW-pad-kw : swX+pad;
        touchFrame(p,swX,yc-ph/2,swW,ph,th,on ? Gold : GoldSoft,
                   on ? Color(0.34f,0.25f,0.08f,0.92f) : Color(0.02f,0.03f,0.05f,0.82f));
        touchFrame(p,kx,yc-ph/2+pad,kw,ph-2*pad,std::max(1,int(1.5f*ms)),
                   on ? Color(1.00f,0.92f,0.62f,1.f) : Color(0.66f,0.68f,0.74f,1.f),
                   on ? Gold                         : Color(0.34f,0.36f,0.42f,1.f));
        const int freeX = on ? swX+th : swX+swW/2;
        font.drawText(p,freeX+(swW/2-th-font.textSize(value).w)/2,yText,value);
        } else {
        const int ph = int(float(rowH)*0.58f);
        const int pw = boxW;
        const int px = xR-pw;
        touchFrame(p,px,yc-ph/2,pw,ph,th,GoldSoft,Color(0.02f,0.03f,0.05f,0.82f));
        const int avail = pw-int(60*ms);
        auto valueFont  = font;
        if(font.textSize(value).w>avail && avail>0)
          valueFont.setScale(ms*0.95f*float(avail)/float(font.textSize(value).w));
        valueFont.drawText(p,px+pw/2-valueFont.textSize(value).w/2,yText,value);
        font.drawText(p,px+int(14*ms),yText,"<");
        font.drawText(p,px+pw-int(14*ms)-font.textSize(">").w,yText,">");
        }
      }
    touchDivider(p,left,xR+int(10*ms),yy+rowH,ms,Hairline,3.f);
    }

  // NB fix 325: the explanations of the page (the texts of the script that are not buttons) and the hint of the chosen row;
  // the touch list showed only the heading, so e.g. the modes of SnC or "set everything to 100%" were never seen
  if(options) {
    std::vector<std::string> used;
    for(auto r:rows)
      used.push_back(touchRowLabel(r,touchControl(r)));
    std::vector<const Item*> infos;
    for(const auto& candidate:hItems) {
      if(!candidate.handle || !candidate.visible || candidate.handle->type!=zenkit::MenuItemType::TEXT ||
         candidate.handle->text[0].empty() || isSelectable(candidate.handle) || candidate.handle->text[0]==heading ||
         std::find(used.begin(),used.end(),candidate.handle->text[0])!=used.end())
        continue;
      infos.push_back(&candidate);
      }
    std::stable_sort(infos.begin(),infos.end(),[](const Item* x, const Item* y) { return x->handle->pos_y<y->handle->pos_y; });

    auto fitLine = [&](const std::string& text, float scale, int maxW, int cx, int baseline) {
      auto f = Resources::font(Resources::FontType::Normal,scale);
      float k = scale;
      while(f.textSize(text).w>maxW && k>scale*0.5f) {
        k *= 0.95f;
        f.setScale(k);
        }
      f.drawText(p,cx-f.textSize(text).w/2,baseline,text);
      };
    if(!infos.empty()) {
      if(rows.size()>=8) {
        fitLine(infos.front()->handle->text[0],ms*0.62f,int(float(W)*0.9f),midX,int(float(H)*0.197f));
        } else {
        // there is room under the rows: all the lines, wrapped
        auto f = Resources::font(Resources::FontType::Normal,ms*0.75f);
        int  y = int(float(H)*(TouchTop+float(rows.size())*TouchRowHeight+0.05f));
        const int maxW = int(float(W)*0.80f);
        for(const auto* info:infos) {
          const std::string& text = info->handle->text[0];
          std::string line;
          size_t at = 0;
          while(at<=text.size()) {
            size_t end = text.find(' ',at);
            if(end==std::string::npos)
              end = text.size();
            const std::string word = text.substr(at,end-at);
            const std::string t    = line.empty() ? word : line+" "+word;
            if(!line.empty() && f.textSize(t).w>maxW) {
              f.drawText(p,midX-f.textSize(line).w/2,y,line);
              y   += int(float(f.pixelSize())*1.15f);
              line = word;
              } else {
              line = t;
              }
            at = end+1;
            }
          if(!line.empty()) {
            f.drawText(p,midX-f.textSize(line).w/2,y,line);
            y += int(float(f.pixelSize())*1.15f);
            }
          y += int(float(f.pixelSize())*0.5f);
          }
        }
      }
    if(auto sel=selectedItem()) {
      const std::string& hint = sel->handle->text[1];
      if(sel->handle->type==zenkit::MenuItemType::TEXT && !hint.empty())
        fitLine(hint,ms*0.7f,int(float(W)*0.9f),midX,int(float(H)*0.925f));
      }
    }

  // description of the selected button and the version
  if(!options) {
    if(auto sel=selectedItem()) {
      const auto& h = sel->handle;
      if(h->type==zenkit::MenuItemType::BUTTON && !h->text[1].empty()) {
        auto small = Resources::font(Resources::FontType::Normal,ms*0.85f);
        const std::string& txt = h->text[1];
        small.drawText(p,midX-small.textSize(txt).w/2,int(float(H)*0.935f),txt);
        touchDivider(p,int(float(W)*0.33f),int(float(W)*0.67f),int(float(H)*0.895f),ms,Gold,5.f);
        }
      }
    }
  if(owner.hasVersionLine()) {
    auto small = Resources::font(Resources::FontType::Disabled,ms*0.8f);
    small.drawText(p,midX-small.textSize(appBuild).w/2,int(float(H)*0.975f),appBuild);
    }

  if(rows.size()>size_t(TouchRows)) {
    auto small = Resources::font(ms);
    const int last = std::min(touch.offset+TouchRows,int(rows.size()));
    string_frm page(touch.offset+1," - ",last," / ",int(rows.size()));
    small.drawText(p,left,int(float(H)*0.975f),page);
    }
  }
/// The frame of the original menu, as large as the screen allows
Tempest::Rect GameMenu::touchFrameRect() const {
  float fw = float(w())*0.96f;
  float fh = float(h())*0.96f;
  const auto orig = originalSize();
  if(orig.w>0 && orig.h>0) {
    const float aspect = float(orig.w)/float(orig.h);
    if(fw/fh>aspect)
      fw = fh*aspect; else
      fh = fw/aspect;
    }
  return Tempest::Rect(int((float(w())-fw)/2),int((float(h())-fh)/2),int(fw),int(fh));
  }

void GameMenu::paintTouchFrame(Painter& p, const Tempest::Rect& r) {
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.38f)));
  p.drawRect(0,0,w(),h());
  if(back!=nullptr) {
    p.setBrush(*back);
    p.drawRect(r.x,r.y,r.w,r.h,0,0,back->w(),back->h());
    } else {
    touchFrame(p,r.x,r.y,r.w,r.h,3,Color(0.45f,0.45f,0.47f,1.f),Color(0.03f,0.03f,0.035f,1.f));
    }
  }

/// The journal for a phone, in the frame of the original one: sections on the left, quests or their notes on the right
GameMenu::LogView GameMenu::touchLogView() const {
  LogView v;
  v.frame = touchFrameRect();
  const auto& f = v.frame;
  auto fx = [&](float n) { return f.x+int(float(f.w)*n); };
  auto fy = [&](float n) { return f.y+int(float(f.h)*n); };

  // slots of the sections are drawn by the picture of the menu
  for(int i=0; i<4; ++i)
    v.tab[i] = Tempest::Rect(fx(0.045f),fy(0.150f+0.1255f*float(i)),int(float(f.w)*0.317f),int(float(f.h)*0.1255f));

  v.area = Tempest::Rect(fx(0.380f),fy(0.070f),int(float(f.w)*0.560f),int(float(f.h)*0.845f));
  v.back = Tempest::Rect(v.area.x,v.area.y,int(float(f.h)*0.085f),int(float(f.h)*0.085f));
  return v;
  }

std::vector<const QuestLog::Quest*> GameMenu::touchLogQuests() const {
  const auto tabs = touchLogTabStatus();
  std::vector<const QuestLog::Quest*> ret;
  if(auto ql = Gothic::inst().questLog()) {
    for(size_t i=0; i<ql->questCount(); ++i) {
      auto& quest = ql->quest(ql->questCount()-i-1); // the newest is the first
      if(isCompatible(quest,tabs[size_t(std::clamp(touchLog.tab,0,3))]))
        ret.push_back(&quest);
      }
    }
  return ret;
  }

/// What each section shows is taken from its button too: "EFFECTS MENU_ITEM_LIST_..." opens a list,
/// whose USERSTRING says the status (CURRENTMISSIONS...). Mods put the buttons in another order
/// (New Balance: Current, Finished, Trade and craft = LOG, Bestiary), so a fixed order is wrong.
std::array<GameMenu::QuestStat,4> GameMenu::touchLogTabStatus() const {
  std::array<QuestStat,4> ret = {QuestStat::Current, QuestStat::Old, QuestStat::Failed, QuestStat::Log};

  std::vector<const Item*> found;
  for(const auto& it:hItems) {
    if(!it.handle || !it.visible || isHidden(it.handle) || it.handle->text[0].empty())
      continue;
    if(it.handle->type==zenkit::MenuItemType::LISTBOX || it.handle->type==zenkit::MenuItemType::SLIDER)
      continue;
    if(it.handle->pos_x>3600 || it.handle->pos_y<600 || it.handle->pos_y>5600)
      continue;
    if(!isSelectable(it.handle))
      continue;
    found.push_back(&it);
    }
  std::sort(found.begin(),found.end(),[](const Item* a, const Item* b){
    return a->handle->pos_y<b->handle->pos_y;
    });
  if(found.size()<4)
    return ret;

  for(size_t i=0; i<4; ++i) {
    for(auto& act:found[i]->handle->on_sel_action_s) {
      std::string_view a = act;
      if(a.rfind("EFFECTS ",0)!=0)
        continue;
      a.remove_prefix(8);
      for(const auto& it:hItems) {
        if(it.handle && it.handle->type==zenkit::MenuItemType::LISTBOX && it.name==a) {
          ret[i] = toStatus(it.handle->user_string[0]);
          break;
          }
        }
      break;
      }
    }
  return ret;
  }

/// Names of the sections are taken from the buttons of the menu, in the order of the screen
std::array<std::string,4> GameMenu::touchLogTabNames() const {
  std::array<std::string,4> names = {"Current","Finished","Failed","Info"};

  // the sections are the selectable texts of the left column
  auto collect = [&](bool selectableOnly) {
    std::vector<const Item*> found;
    for(const auto& it:hItems) {
      if(!it.handle || !it.visible || isHidden(it.handle) || it.handle->text[0].empty())
        continue;
      if(it.handle->type==zenkit::MenuItemType::LISTBOX || it.handle->type==zenkit::MenuItemType::SLIDER)
        continue;
      if(it.handle->pos_x>3600 || it.handle->pos_y<600 || it.handle->pos_y>5600)
        continue;
      if(selectableOnly && !isSelectable(it.handle))
        continue;
      found.push_back(&it);
      }
    std::sort(found.begin(),found.end(),[](const Item* a, const Item* b){
      return a->handle->pos_y<b->handle->pos_y;
      });
    return found;
    };

  auto found = collect(true);
  if(found.size()<4)
    found = collect(false);
  if(found.size()>=4) {
    for(size_t i=0; i<4; ++i)
      names[i] = found[i]->handle->text[0];
    }
  return names;
  }

void GameMenu::mobileLogTouch(float px, float py, int phase) {
  const auto v = touchLogView();
  if(phase==0) {
    touchLog.drag   = 0;
    touchLog.startY = py;
    if(v.area.contains(int(px),int(py))) {
      touchLog.drag        = touchLog.notes ? 2 : 1;
      touchLog.startScroll = touchLog.notes ? touchLog.textScroll : touchLog.listScroll;
      }
    return;
    }
  if(phase>=2 || touchLog.drag==0) {
    touchLog.drag = 0;
    return;
    }

  // a finger that only trembles is a tap, not a scroll
  const float dead = float(h())*0.012f;
  float dy = touchLog.startY-py;
  dy = dy>dead ? dy-dead : dy<-dead ? dy+dead : 0.f;

  if(touchLog.drag==1)
    touchLog.listScroll = std::clamp(touchLog.startScroll+dy,0.f,float(touchLog.listMax)); else
    touchLog.textScroll = std::clamp(touchLog.startScroll+dy,0.f,float(touchLog.textMax));
  update();
  }

void GameMenu::mobileLogTap(float px, float py) {
  const auto v = touchLogView();
  for(int i=0; i<4; ++i) {
    if(!v.tab[i].contains(int(px),int(py)))
      continue;
    touchLog.tab        = i;
    touchLog.sel        = 0;
    touchLog.notes      = false;
    touchLog.listScroll = 0;
    touchLog.textScroll = 0;
    Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_BROWSE"));
    update();
    return;
    }

  if(touchLog.notes) {
    if(v.back.contains(int(px),int(py))) {
      touchLog.notes = false;
      Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_BROWSE"));
      update();
      }
    return;
    }

  if(v.area.contains(int(px),int(py))) {
    const int at = int(py)-v.area.y+int(touchLog.listScroll);
    for(size_t i=0; i<touchLog.rows.size(); ++i) {
      if(at<touchLog.rows[i].first || at>=touchLog.rows[i].first+touchLog.rows[i].second)
        continue;
      touchLog.sel        = int(i);
      touchLog.notes      = true;
      touchLog.textScroll = 0;
      Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_SELECT"));
      update();
      return;
      }
    }
  }

void GameMenu::paintTouchLog(Painter& p) {
  const auto  v  = touchLogView();
  const auto& f  = v.frame;
  const float ms = std::min(float(f.w)/1000.f,float(f.h)/700.f)*Gothic::interfaceScale(this);
  const int   W  = w();
  const int   H  = h();

  paintTouchFrame(p,f);

  // sections: the text is in the middle of its slot, the chosen one is bright
  const auto names = touchLogTabNames();
  for(int i=0; i<4; ++i) {
    auto font = Resources::font(i==touchLog.tab ? Resources::FontType::Hi : Resources::FontType::Normal,ms*1.15f);
    const auto& r  = v.tab[i];
    const int   pw = r.w-int(24*ms);
    const int   th = font.textSize(pw,names[size_t(i)]).h;
    font.drawText(p,r.x+int(12*ms),r.y+(r.h-th)/2+font.pixelSize(),pw,0,names[size_t(i)],Tempest::AlignHCenter);
    if(i==touchLog.tab) {
      const int   tw = font.textSize(pw,names[size_t(i)]).w;
      const float cy = float(r.y)+float(r.h)*0.5f;
      const float d  = 4.5f*ms;
      touchDiamond(p,float(r.x+r.w/2-tw/2)-14*ms,cy,d,Gold);
      touchDiamond(p,float(r.x+r.w/2+tw/2)+14*ms,cy,d,Gold);
      }
    }

  // day and time: the texts of the menu on the left, as the original has put them
  {
    auto fnt = Resources::font(Resources::FontType::Normal,ms*0.95f);
    for(const auto& it:hItems) {
      if(!it.handle || !it.visible || it.handle->type!=zenkit::MenuItemType::TEXT || it.handle->text[0].empty())
        continue;
      if(it.handle->pos_x>3000 || it.handle->pos_y<5000)
        continue;
      const int x = f.x+int(float(f.w)*float(it.handle->pos_x)/8192.f);
      const int y = f.y+int(float(f.h)*float(it.handle->pos_y)/8192.f);
      fnt.drawText(p,x,y+fnt.pixelSize(),it.handle->text[0]);
      }
  }

  const auto quests = touchLogQuests();
  touchLog.sel = std::clamp(touchLog.sel,0,std::max(0,int(quests.size())-1));
  if(quests.empty())
    touchLog.notes = false;

  const auto& a   = v.area;
  const int   pad = int(12*ms);

  if(!touchLog.notes) {
    // list of the quests
    auto fnt = Resources::font(Resources::FontType::Normal,ms*1.05f);
    touchLog.rows.clear();
    int y = 0;
    for(auto* q:quests) {
      const int th = fnt.textSize(a.w-2*pad,q->name).h;
      const int rh = std::max(th+2*pad,int(float(f.h)*0.085f));
      touchLog.rows.emplace_back(y,rh);
      y += rh;
      }
    touchLog.listMax    = std::max(0,y-a.h);
    touchLog.listScroll = std::clamp(touchLog.listScroll,0.f,float(touchLog.listMax));

    p.setScissor(a.x,a.y,a.w,a.h);
    for(size_t i=0; i<quests.size(); ++i) {
      const int ry = a.y+touchLog.rows[i].first-int(touchLog.listScroll);
      const int rh = touchLog.rows[i].second;
      if(ry+rh<a.y || ry>a.y+a.h)
        continue;
      const int th = fnt.textSize(a.w-2*pad,quests[i]->name).h;
      fnt.drawText(p,a.x+pad,ry+(rh-th)/2+fnt.pixelSize(),a.w-2*pad,0,quests[i]->name,Tempest::AlignLeft);
      touchBar(p,a.x+pad,ry+rh,a.x+a.w-pad,1,Hairline);
      }
    p.setScissor(0,0,W,H);

    if(touchLog.listMax>0) {
      const int bw = std::max(3,int(3*ms));
      const int th = std::max(bw*4,int(float(a.h)*float(a.h)/float(a.h+touchLog.listMax)));
      const int ty = a.y+int(float(a.h-th)*touchLog.listScroll/float(touchLog.listMax));
      p.setBrush(Brush(Color(0.86f,0.68f,0.30f,0.75f)));
      p.drawRect(a.x+a.w-bw-2,ty,bw,th);
      }
    return;
    }

  // notes of the quest
  auto head = Resources::font(Resources::FontType::Hi,ms*1.1f);
  auto fnt  = Resources::font(Resources::FontType::Normal,ms*0.95f);
  auto& q   = *quests[size_t(touchLog.sel)];

  // the way back to the list
  {
    const auto& b = v.back;
    const float r  = float(b.w)*0.18f;
    const float cx = float(b.x)+float(b.w)*0.5f;
    const float cy = float(b.y)+float(b.h)*0.5f;
    const float th = std::max(2.f,2.5f*ms);
    touchStroke(p,cx+r*0.6f,cy-r*1.5f,cx-r*0.8f,cy,th,Gold);
    touchStroke(p,cx-r*0.8f,cy,cx+r*0.6f,cy+r*1.5f,th,Gold);
    }

  const int hx = a.x+v.back.w;
  const int hw = a.w-v.back.w-pad;
  const int hh = std::max(head.textSize(hw,q.name).h,v.back.h);
  head.drawText(p,hx,a.y+(hh-head.textSize(hw,q.name).h)/2+head.pixelSize(),hw,0,q.name,Tempest::AlignLeft);
  touchDivider(p,a.x+pad,a.x+a.w-pad,a.y+hh+int(4*ms),ms,Gold,4.f);

  const Tempest::Rect view(a.x,a.y+hh+int(12*ms),a.w,a.h-hh-int(12*ms));
  const int tw = view.w-2*pad;

  int total = pad;
  for(auto& e:q.entry)
    total += fnt.textSize(tw,e).h+pad*2;
  touchLog.textMax    = std::max(0,total-view.h);
  touchLog.textScroll = std::clamp(touchLog.textScroll,0.f,float(touchLog.textMax));

  p.setScissor(view.x,view.y,view.w,view.h);
  int y = view.y+pad-int(touchLog.textScroll);
  for(auto& e:q.entry) {
    fnt.drawText(p,view.x+pad,y+fnt.pixelSize(),tw,0,e,Tempest::AlignLeft);
    y += fnt.textSize(tw,e).h+pad;
    touchBar(p,view.x+pad,y,view.x+view.w-pad,1,Hairline);
    y += pad;
    }
  p.setScissor(0,0,W,H);

  if(touchLog.textMax>0) {
    const int bw = std::max(3,int(3*ms));
    const int th = std::max(bw*4,int(float(view.h)*float(view.h)/float(view.h+touchLog.textMax)));
    const int ty = view.y+int(float(view.h-th)*touchLog.textScroll/float(touchLog.textMax));
    p.setBrush(Brush(Color(0.86f,0.68f,0.30f,0.75f)));
    p.drawRect(view.x+view.w-bw-2,ty,bw,th);
    }
  }

#endif

void GameMenu::paintEvent(PaintEvent &e) {
  const float scale = fontScale();

  Painter p(e);
  p.setScissor(-x(),-y(),owner.w(),owner.h());
#ifdef OPENGOTHIC_TOUCH_UI
  if(saves!=nullptr) {
    saves->paint(p,w(),h());
    return;
    }
  if(optView.host) {
    paintOptionsHost(p);
    return;
    }
  if(embedded) {
    paintPanel(p);
    return;
    }
  if(isNbStatus()) {
    paintNbStatus(p);
    return;
    }
  if(touch.log) {
    paintTouchLog(p);
    return;
    }
  if(touch.list) {
    paintTouch(p);
    return;
    }
#endif

  if(back) {
    p.setBrush(*back);
    p.drawRect(0,0,w(),h(),
               0,0,back->w(),back->h());
    }

  for(auto& hItem:hItems)
    drawItem(p,hItem);

  if(menu->flags & zenkit::MenuFlag::SHOW_INFO) {
    if(auto sel=selectedItem()) {
      auto& item = sel->handle;
      if(item->text->size()>0) {
        auto             fnt   = Resources::font(scale);
        std::string_view txt   = item->text[1];
        int              tw    = fnt.textSize(txt).w;

        fnt.drawText(p,(w()-tw)/2,h()-int(7*scale),txt);
        }
      }
    }

  if(owner.hasVersionLine()) {
    auto&       fnt   = Resources::font(scale);
    fnt.drawText(p, w()-fnt.textSize(appBuild).w-int(25*scale), h()-int(25*scale), appBuild);
    }
  }

void GameMenu::drawItem(Painter& p, Item& hItem) {
  if(!hItem.visible || hItem.name.empty())
    return;
  if(isHidden(hItem.handle))
    return;

  auto& item  = hItem.handle;
  auto flags = item->flags;
  getText(hItem,textBuf);

  const auto rect = itemRect(hItem);
  const int x = rect.x, y = rect.y, szX = rect.w, szY = rect.h;

  if(hItem.img && !hItem.img->isEmpty()) {
    p.setBrush(*hItem.img);
    p.drawRect(x,y,szX,szY,
               0,0,hItem.img->w(),hItem.img->h());
    }

  auto fnt = getTextFont(hItem);
  int  tw  = szX;
  int  th  = szY;

  AlignFlag txtAlign=NoAlign;
  if(flags & zenkit::MenuItemFlag::CENTERED) {
    txtAlign = AlignHCenter | AlignVCenter;
    }

  //p.setBrush(Color(1,1,1,1));
  //p.drawRect(x,y,szX,szY);
  {
  int padd = 0;
  if((flags & zenkit::MenuItemFlag::MULTILINE) &&
     std::min(tw,th)>100*2+fnt.pixelSize()) {
    padd = 100; // TODO: find out exact padding formula
    }
  auto tRect   = Rect(x+padd,y+fnt.pixelSize()+padd,
                      tw-2*padd, th-2*padd);

  if(flags & zenkit::MenuItemFlag::MULTILINE) {
    int lineCnt     = fnt.lineCount(tRect.w,textBuf.data());
    int linesInView = tRect.h/fnt.pixelSize();

    hItem.scroll = std::min(hItem.scroll, std::max(lineCnt-linesInView,0));
    hItem.scroll = std::max(hItem.scroll, 0);
    if(lineCnt>linesInView+hItem.scroll) {
      p.setBrush(*down);
      p.drawRect(x+(tw-down->w())/2, y+th-padd,
                 down->w(), down->h());
      }
    if(hItem.scroll>0) {
      p.setBrush(*up);
      p.drawRect(x+(tw-up->w())/2, y+padd-up->h(),
                 up->w(), up->h());
      }
    } else {
    tRect.h = std::max(tRect.h, fnt.pixelSize());
    }

  fnt.drawText(p, tRect.x,tRect.y, tRect.w, tRect.h,
               textBuf.data(), txtAlign, hItem.scroll);
  }

  if(item->type==zenkit::MenuItemType::SLIDER && slider!=nullptr) {
    drawSlider(p,hItem,x,y,szX,szY);
    }
  else if(item->type==zenkit::MenuItemType::LISTBOX) {
    if(auto ql = Gothic::inst().questLog()) {
      const int px = int(float(w()*item->frame_sizex)/scriptDiv);
      const int py = int(float(h()*item->frame_sizey)/scriptDiv);

      auto st = toStatus(item->user_string[0]);
      drawQuestList(p, hItem, x+px,y+py, szX-2*px,szY-2*py, *ql,st);
      }
    }
  else if(item->type==zenkit::MenuItemType::INPUT) {
    string_frm textBuf;
    if(item->on_chg_set_option_section=="KEYS") {
      auto keys = Gothic::settingsGetS(item->on_chg_set_option_section, item->on_chg_set_option);
      if(&hItem!=ctrlInput)
        textBuf = KeyCodec::keysStr(keys); else
        textBuf = "_";
      }
    else {
      auto str = string_frm(item->text[0]);
      if(str.empty() && &hItem!=ctrlInput && saveSlotId(hItem)!=size_t(-1))
        str = "---";
      if(&hItem!=ctrlInput)
        textBuf = std::string_view(str); else
        textBuf = string_frm(str,"_");
      }

    fnt.drawText(p,
                 x,y+fnt.pixelSize(),
                 szX, std::max(szY,fnt.pixelSize()),
                 textBuf,
                 txtAlign);
    }
  }

void GameMenu::drawSlider(Painter& p, Item& it, int x, int y, int sw, int sh) {
  float k = float(sh/2)/float(slider->h());
  int w = int(float(slider->w())*k);
  int h = int(float(slider->h())*k);
  p.setBrush(*slider);

  auto& sec = it.handle->on_chg_set_option_section;
  auto& opt = it.handle->on_chg_set_option;
  if(sec.empty() || opt.empty())
    return;

  float v  = Gothic::settingsGetF(sec, opt);
  int   dx = int(float(sw-w)*std::max(0.f,std::min(v,1.f)));
  p.drawRect(x+dx,y+(sh-h)/2,w,h,
             0,0,p.brush().w(),p.brush().h());
  }

void GameMenu::drawQuestList(Painter& p, Item& it, int x, int y, int w, int h,
                             const QuestLog& log, QuestStat st) {
  int     itY       = y;
  int32_t listId    = -1;
  int32_t listLen   = numQuests(&log,st);
  int32_t listBegin = it.scroll;
  int32_t listEnd   = listLen;

  const float scale = fontScale();
  for(size_t i=0; i<log.questCount(); i++) {
    auto& quest = log.quest(log.questCount()-i-1);
    if(!isCompatible(quest,st))
      continue;
    ++listId;
    if(listId<listBegin)
      continue;

    auto ft = Resources::FontType::Normal;
    if(listId==it.value && selectedItem()==&it)
      ft = Resources::FontType::Hi;

    auto& fnt = Resources::font(it.handle->fontname,ft,scale);
    auto sz  = fnt.textSize(w,quest.name);
    if(itY+sz.h>h+y) {
      listEnd = listId;
      break;
      }

    fnt.drawText(p,x,itY+int(fnt.pixelSize()),w,sz.h,quest.name,Tempest::AlignLeft);
    itY+=sz.h;
    }

  if(listBegin>it.value) {
    it.scroll = std::max(it.scroll-1,0);
    update();
    }
  if(listEnd<=it.value) {
    it.scroll = std::min(it.scroll+1,listLen);
    update();
    }

  if(listEnd<listLen && down!=nullptr) {
    p.setBrush(*down);
    p.drawRect(x+w-down->w(),y+h-down->h(),
               down->w(),down->h());
    }
  if(listBegin>0 && up!=nullptr) {
    p.setBrush(*up);
    p.drawRect(x+w-up->w(),y,
               up->w(),up->h());
    }
  }

void GameMenu::resizeEvent(SizeEvent &) {
  onTick();
  }

Rect GameMenu::itemRect(const Item& it) const {
  const auto& item = it.handle;
  const int dimx = item->dim_x!=-1 ? item->dim_x : 8192;
  const int dimy = item->dim_y!=-1 ? item->dim_y : 750;
  return Rect(int(float(w()*item->pos_x)/scriptDiv),int(float(h()*item->pos_y)/scriptDiv),
              int(float(w()*dimx)/scriptDiv),int(float(h()*dimy)/scriptDiv));
  }

GameMenu::Item* GameMenu::touchHitTest(Item& p, Point pos) {
  auto* it = &p;
  while(it!=nullptr) {
    auto rect = itemRect(*it);
    if(rect.contains(pos))
      return it;
    if(it->handle->flags & zenkit::MenuItemFlag::EFFECTS) {
      auto next=selectedNextItem(it);
      if(next!=&p)
        it=next;
      } else {
      it=nullptr;
      }
    }
  return nullptr;
  }

void GameMenu::onBeginTouch(Point pos) {
  touchSlider = nullptr;
  touchActive = false;

  // reverse of draw order
  for(uint32_t i = zenkit::IMenu::item_count; i-- > 0;) {
    if(hItems[i].handle==nullptr)
      continue;
    auto& item = hItems[i].handle;
    if(!isEnabled(item) || isHidden(item))
      continue;
    if(!isSelectable(item))
      continue;
    auto hit = touchHitTest(hItems[i], pos);
    if(hit==nullptr)
      continue;
    setSelection(int(i), -1);
    if(auto s = selectedItem()) {
      updateSavThumb(*s);
      touchActive = true;
      }
    if(hit->handle->type==zenkit::MenuItemType::SLIDER) {
      touchSlider = hit;
      break;
      }
    break;
    }
  }

void GameMenu::onDragTouch(Point pos) {
  if(touchSlider==nullptr)
    return;
  const auto  rect = itemRect(*touchSlider);
  const auto& sec  = touchSlider->handle->on_chg_set_option_section;
  const auto& opt  = touchSlider->handle->on_chg_set_option;
  if(rect.w<=0 || sec.empty() || opt.empty())
    return;

  float value = std::clamp(float(pos.x-rect.x)/float(rect.w),0.f,1.f) * 100.f;
  float stp   = sliderStep(touchSlider->handle) * 100.f;
  if(stp<=1.f)
    stp = 1.f;

  value = std::clamp(std::round(value/stp)*stp,0.f,100.f);

  Gothic::settingsSetF(sec,opt,value/100.f);
  update();
  }

void GameMenu::onEndTouch(bool activate) {
  const bool tap = touchActive && touchSlider==nullptr;
  touchSlider = nullptr;
  touchActive = false;
  if(activate && tap)
    onKeyboard(KeyCodec::ActionGeneric);
  }

void GameMenu::onKeyboard(KeyCodec::Action key) {
#ifdef OPENGOTHIC_TOUCH_UI
  if(saves!=nullptr) {
    if(key==KeyCodec::Forward)
      saves->step(-1);
    else if(key==KeyCodec::Back)
      saves->step(+1);
    else if(key==KeyCodec::ActionGeneric)
      saves->confirm();
    update();
    finishSaves();
    return;
    }
  if(optView.host && !optView.cats.empty()) {
    if(key==KeyCodec::Forward || key==KeyCodec::Back) {
      const int n = int(optView.cats.size());
      optionsSelect((optView.active+(key==KeyCodec::Forward ? n-1 : 1))%n);
      } else
    if(optView.pane!=nullptr) {
      optView.pane->onKeyboard(key);
      }
    update();
    return;
    }
#endif
  auto sel = selectedItem();
  if(sel!=nullptr && isHorSelectable(sel->handle)) {
    if(key==KeyCodec::Left)
      key = KeyCodec::Forward;
    else if(key==KeyCodec::Right)
      key = KeyCodec::Back;
    }

  if(key==KeyCodec::Forward || key==KeyCodec::Back) {
    Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_BROWSE"));
    const int dy = (key==KeyCodec::Forward) ? -1 : +1;
    setSelection(int(curItem)+dy, dy);
    if(auto s = selectedItem())
      updateSavThumb(*s);
    update();
    }

  if((key==KeyCodec::Left || key==KeyCodec::Right) && sel!=nullptr) {
    const int dx = (key==KeyCodec::Left) ? -1 : +1;
    exec(*sel,dx,key);
    }

  if(key==KeyCodec::ActionGeneric && sel!=nullptr) {
    Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_SELECT"));
    exec(*sel,0,key);
    }
  if(key==KeyCodec::K_Del && sel!=nullptr) {
    Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_SELECT"));
    exec(*sel,0,key);
    }
  }

void GameMenu::onTick() {
  update();

#ifdef OPENGOTHIC_TOUCH_UI
  if(embedded)
    return;   // the panel of the options sets the place of it
  if(optView.host) {
    resize(owner.size());
    setPosition(0,0);
    optionsUpdate();
    return;
    }
  if(touch.list || touch.log || saves!=nullptr || isNbStatus()) {
    resize(owner.size());
    setPosition(0,0);
    return;
    }

  {
    const auto orig = originalSize();
    if(orig.w>0 && orig.h>0) {
      touchK = std::min(0.96f*float(owner.w())/float(orig.w),0.96f*float(owner.h())/float(orig.h));
      resize(int(float(orig.w)*touchK),int(float(orig.h)*touchK));
      setPosition((owner.w()-w())/2,(owner.h()-h())/2);
      return;
      }
  }
#endif
  const float scale = Gothic::interfaceScale(this);
  const float fx    = 640.0f * scale;
  const float fy    = 480.0f * scale;

  const float wx = float(owner.w());
  const float wy = float(owner.h());

  Size size = {0, 0};
  if(menu->flags & zenkit::MenuFlag::DONT_SCALE_DIMENSION) {
    size = {int(float(menu->dim_x)*fx/scriptDiv),int(float(menu->dim_y)*fy/scriptDiv)};
    } else {
    size = {int(float(menu->dim_x)*wx/scriptDiv),int(float(menu->dim_y)*wy/scriptDiv)};
    }
  resize(size);

  if(menu->flags & zenkit::MenuFlag::ALIGN_CENTER) {
    setPosition((owner.w()-w())/2, (owner.h()-h())/2);
    } else {
    setPosition(int(float(menu->pos_x)/scriptDiv*fx), int(float(menu->pos_y)/scriptDiv*fy));
    }
  }

void GameMenu::processMusicTheme() {
  // CoM leaves C_MENU.MUSICTHEME empty: KmLib normally starts its menu
  // recording outside the script theme system. Select it explicitly here.
  const auto& music = Gothic::musicDef();
  if(!Gothic::inst().isInGame() && music.hasRecordedMusic()) {
    if(auto theme = music["SYS_MENU"]) {
      GameMusic::inst().clearTrackOverride();
      GameMusic::inst().setMusic(*theme,GameMusic::mkTags(GameMusic::Std,GameMusic::Day));
      GameMusic::inst().setMenuMute(true);   // NB fix 282
      }
    return;
    }
  if(menu->music_theme=="SYS_MENU") {
    GameMusic::inst().clearTrackOverride();
    GameMusic::inst().setMenuMute(true);   // NB fix 282: the music of the menu is silent
    }
  if(auto theme = music[menu->music_theme])
    GameMusic::inst().setMusic(*theme,GameMusic::mkTags(GameMusic::Std,GameMusic::Day));
  }

GameMenu::Item *GameMenu::selectedItem() {
  if(curItem<zenkit::IMenu::item_count)
    return &hItems[curItem];
  return nullptr;
  }

GameMenu::Item* GameMenu::selectedNextItem(Item *it) {
  uint32_t cur=curItem+1;
  for(uint32_t i=0;i<zenkit::IMenu::item_count;++i)
    if(&hItems[i]==it) {
      cur=i+1;
      break;
      }

  for(int i=0;i<zenkit::IMenu::item_count;++i,cur++) {
    cur%=zenkit::IMenu::item_count;

    auto& it=hItems[cur].handle;
    if(isEnabled(it))
      return &hItems[cur];
    }
  return nullptr;
  }

GameMenu::Item* GameMenu::selectedContentItem(Item *it) {
  uint32_t cur=curItem+1;
  for(uint32_t i=0;i<zenkit::IMenu::item_count;++i)
    if(&hItems[i]==it) {
      cur=i+1;
      break;
      }

  for(int i=0;i<zenkit::IMenu::item_count;++i,cur++) {
    cur%=zenkit::IMenu::item_count;

    auto& it=hItems[cur].handle;
    if(isEnabled(it) && it->type==zenkit::MenuItemType::TEXT)
      return &hItems[cur];
    }
  return nullptr;
  }

void GameMenu::setSelection(int desired, int seek) {
  uint32_t cur=uint32_t(desired);
  for(int i=0; i<zenkit::IMenu::item_count; ++i,cur+=uint32_t(seek)) {
    cur%=zenkit::IMenu::item_count;

    auto& it=hItems[cur].handle;
    if(isSelectable(it) && isEnabled(it)){
      curItem=cur;
      for(size_t i=0;i<zenkit::IMenuItem::select_action_count;++i)
        if(it->on_sel_action[i]==int(zenkit::MenuItemSelectAction::EXECUTE_COMMANDS))
          execCommands(it->on_sel_action_s[i],false,KeyCodec::Idle);
      return;
      }
    }
  curItem=uint32_t(-1);
  }

void GameMenu::getText(const Item& it, std::vector<char> &out) {
  if(out.size()==0)
    out.resize(1);
  out[0]='\0';

  const auto& src = it.handle->text[0];
  if(it.handle->type==zenkit::MenuItemType::TEXT) {
    size_t size = src.size();
    out.resize(size+1);
    std::memcpy(out.data(),src.c_str(),size+1);
    return;
    }

  if(it.handle->type==zenkit::MenuItemType::CHOICEBOX) {
    strEnum(src,it.value,out);
    return;
    }
  }

float GameMenu::fontScale() const {
  return Gothic::interfaceScale(this)*touchK;
  }

/// Size of the menu as the original interface shows it
Tempest::Size GameMenu::originalSize() const {
  const float scale = Gothic::interfaceScale(this);
  const float fx    = 640.0f * scale;
  const float fy    = 480.0f * scale;
  const float wx    = float(owner.w());
  const float wy    = float(owner.h());
  if(menu->flags & zenkit::MenuFlag::DONT_SCALE_DIMENSION)
    return {int(float(menu->dim_x)*fx/scriptDiv),int(float(menu->dim_y)*fy/scriptDiv)};
  return {int(float(menu->dim_x)*wx/scriptDiv),int(float(menu->dim_y)*wy/scriptDiv)};
  }

const GthFont& GameMenu::getTextFont(const GameMenu::Item &it) {
  const float scale = fontScale();
  GthFont ret;
  if(!isEnabled(it.handle))
    return Resources::font(it.handle->fontname, Resources::FontType::Disabled, scale);
  if(&it==selectedItem())
    return Resources::font(it.handle->fontname, Resources::FontType::Hi, scale);
  return Resources::font(it.handle->fontname, Resources::FontType::Normal, scale);
  }

bool GameMenu::isSelectable(const std::shared_ptr<zenkit::IMenuItem>& item) {
  return item != nullptr && (item->flags & zenkit::MenuItemFlag::SELECTABLE) && !isHidden(item);
  }

bool GameMenu::isHorSelectable(const std::shared_ptr<zenkit::IMenuItem>& item) {
  return item != nullptr && (item->flags & zenkit::MenuItemFlag::HOR_SELECTABLE) && !isHidden(item);
  }

bool GameMenu::isEnabled(const std::shared_ptr<zenkit::IMenuItem>& item) {
  if(item==nullptr)
    return false;
  if((item->flags & zenkit::MenuItemFlag::ONLY_INGAME) && !Gothic::inst().isInGameAndAlive())
    return false;
  if((item->flags & zenkit::MenuItemFlag::ONLY_OUTGAME) && Gothic::inst().isInGameAndAlive())
    return false;
  return true;
  }

bool GameMenu::isHidden(const std::shared_ptr<zenkit::IMenuItem>& item) {
  if(item==nullptr)
    return false;
  if(item->hide_if_option_set.empty())
    return false;

  auto opt = Gothic::inst().settingsGetI(item->hide_if_option_section_set,
                                         item->hide_if_option_set);
  return opt==item->hide_on_value;
  }

float GameMenu::sliderStep(const std::shared_ptr<zenkit::IMenuItem>& item) {
  if(item==nullptr || item->type!=zenkit::MenuItemType::SLIDER)
    return 0;
  float v = item->user_float[0];
  if(v==0.f)
    return 0.03f; // error?
  return 1.f/v;
  }

void GameMenu::exec(Item &p, int slideDx, KeyCodec::Action hint) {
  auto* it = &p;
  while(it!=nullptr) {
    if(it==&p)
      execSingle(*it,slideDx,hint); else
      execChgOption(*it,slideDx);
    if(it->handle->flags & zenkit::MenuItemFlag::EFFECTS) {
      auto next=selectedNextItem(it);
      if(next!=&p)
        it=next;
      } else {
      it=nullptr;
      }
    }

#ifdef OPENGOTHIC_TOUCH_UI
  if(embedded) {
    closeFlag = false;
    exitFlag  = false;
    return;
    }
#endif
  if(closeFlag)
    owner.closeAll();
  else if(exitFlag)
    owner.popMenu();
  }

void GameMenu::execSingle(Item &it, int slideDx, KeyCodec::Action hint) {
  auto& item          = it.handle;
  auto& onSelAction   = item->on_sel_action;
  auto& onSelAction_S = item->on_sel_action_s;
  auto& onEventAction = item->on_event_action;

  if(item->type==zenkit::MenuItemType::INPUT && slideDx==0) {
    ctrlInput = &it;
    if(item->on_chg_set_option.empty()) {
      SavNameDialog dlg{item->text[0]};
      if(it.savHdr.version==0)
        dlg.text = "";
      dlg.resize(owner.size());
      dlg.exec();
      ctrlInput = nullptr;
      if(!dlg.accepted)
        return;
      }
    else if(hint==KeyCodec::K_Del) {
      keyCodec.clear(item->on_chg_set_option_section, item->on_chg_set_option);
      updateItem(it);
      ctrlInput = nullptr;
      return; //HACK: there is a SEL_ACTION_BACK token in same item
      }
    else {
      KeyEditDialog dlg;
      dlg.resize(owner.size());
      dlg.exec();
      ctrlInput = nullptr;

      if(dlg.key==Event::K_ESCAPE && dlg.mkey==Event::ButtonNone)
        return;
      int32_t next = 0;
      if(dlg.key==Event::K_ESCAPE)
        next = KeyCodec::keyToCode(dlg.mkey); else
        next = KeyCodec::keyToCode(dlg.key);
      keyCodec.set(item->on_chg_set_option_section, item->on_chg_set_option, next);
      updateItem(it);
      return; //HACK: there is a SEL_ACTION_BACK token in same item
      }
    }

  for(size_t i=0; i<zenkit::IMenuItem::select_action_count; ++i) {
    auto action = zenkit::MenuItemSelectAction(onSelAction[i]);
    switch(action) {
      case zenkit::MenuItemSelectAction::UNKNOWN:
        break;
      case zenkit::MenuItemSelectAction::BACK:
        Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_ESC"));
        exitFlag = true;
        break;
      case zenkit::MenuItemSelectAction::START_MENU:
        // NB fix 325: the difficulty of a new game. The plugin of NB writes it when the page of the level is opened, and the
        // scripts read it at the start (RX_LoadDiffSettings: bMainDiff 0 - "Gothic", 1 - "Nightmare"). Without it every new game
        // was "Gothic" and the options of Nightmare had no effect.
        if(onSelAction_S[i]=="MENU_OPTIONS_GOTHIC") {
          Gothic::settingsSetI("AST","bMainDiff",0);
          Gothic::settingsSetI("AST","bNewLegPlusNB",0);
          // NB fix 326: the options of the Nightmare page stay in Gothic.ini; "Zapisywanie w dowolnym miejscu" (bIsGothicNightmare)
          // makes the scripts treat a "Gothic" game as Nightmare (tables of LP per level, 150% of the life...) and the
          // "PN na poziom" of this page is ignored
          Gothic::settingsSetI("AST","bIsGothicNightmare",0);
          Gothic::settingsSetI("AST","bIsArenaNightmare",0);
          } else
        if(onSelAction_S[i]=="MENU_OPTIONS_NIGHTMARE") {
          Gothic::settingsSetI("AST","bMainDiff",1);
          Gothic::settingsSetI("AST","bNewLegPlusNB",0);
          } else
        if(onSelAction_S[i]=="MENU_OPTIONS_NIGHTMARE_PLUS") {
          Gothic::settingsSetI("AST","bMainDiff",1);
          Gothic::settingsSetI("AST","bNewLegPlusNB",1);
          }
        if(vm->find_symbol_by_name(onSelAction_S[i]) != nullptr)
          owner.pushMenu(new GameMenu(owner,keyCodec,*vm,onSelAction_S[i],keyClose()));
        break;
      case zenkit::MenuItemSelectAction::START_ITEM:
        break;
      case zenkit::MenuItemSelectAction::CLOSE:
        Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx("MENU_ESC"));

        if(onSelAction_S[i]=="NEW_GAME") {
          Gothic::inst().onStartGame(Gothic::inst().defaultWorld());
          }
        else if(onSelAction_S[i]=="LEAVE_GAME") {
          Log::i("Exiting, by item action (`LEAVE_GAME`)");
          Tempest::SystemApi::exit();
          }
        else if(onSelAction_S[i]=="SAVEGAME_SAVE") {
          execSaveGame(it);
          }
        else if(onSelAction_S[i]=="SAVEGAME_LOAD"){
          if (!execLoadGame(it)){
            break;
          }
        }
        closeFlag = true;
        break;
      case zenkit::MenuItemSelectAction::CON_COMMANDS:
        // TODO: inline marvin commands
        break;
      case zenkit::MenuItemSelectAction::PLAY_SOUND:
        Gothic::inst().emitGlobalSound(Gothic::inst().loadSoundFx(onSelAction_S[i]));
        break;
      case zenkit::MenuItemSelectAction::EXECUTE_COMMANDS:
        execCommands(onSelAction_S[i],true,hint);
        break;
      }
    }

  if(onEventAction[int(zenkit::MenuItemSelectEvent::EXECUTE)]>0){
    auto* sym = vm->find_symbol_by_index(uint32_t(onEventAction[int(zenkit::MenuItemSelectEvent::EXECUTE)]));
    if (sym != nullptr)
      vm->call_function(sym);
    }

  execChgOption(it,slideDx);
  }

void GameMenu::execChgOption(Item &item, int slideDx) {
  auto& sec = item.handle->on_chg_set_option_section;
  auto& opt = item.handle->on_chg_set_option;
  if(sec.empty() || opt.empty())
    return;

  if(item.handle->type==zenkit::MenuItemType::SLIDER && slideDx!=0) {
    updateItem(item);
    float v = Gothic::settingsGetF(sec, opt);
    float s = sliderStep(item.handle);
    v  = std::max(0.f,std::min(v+float(slideDx)*s,1.f));
    Gothic::settingsSetF(sec, opt, v);
    }
  if(item.handle->type==zenkit::MenuItemType::CHOICEBOX) {
    updateItem(item);
    const int cnt = int(strEnumSize(item.handle->text[0]));
#if defined(__MOBILE_PLATFORM__)
    if(slideDx==0 && cnt>0)
      item.value = (item.value+1)%cnt; else
      item.value += slideDx;
#else
    if(slideDx==0 && cnt==2)
      slideDx = 1;
    item.value += slideDx;
#endif
    if(cnt>0)
      item.value = std::clamp(item.value,0,cnt-1);  else
      item.value = 0;
    Gothic::settingsSetI(sec, opt, item.value);
    }
  }

void GameMenu::execSaveGame(const GameMenu::Item& item) {
  const size_t id = saveSlotId(item);
  if(id==size_t(-1))
    return;

  const std::string fname = Gothic::inst().saveFileName(id);
  Gothic::inst().save(fname,item.handle->text[0]);
  }

bool GameMenu::execLoadGame(const GameMenu::Item &item) {
  if(auto* w = Gothic::inst().world(); w!=nullptr && w->script().dmaLoadDisabled())
    return false;
  const size_t id = saveSlotId(item);
  if(id==size_t(-1))
    return false;

  const std::string fname = Gothic::inst().saveFileName(id);
  if(!FileUtil::exists(TextCodec::toUtf16(fname.c_str())))
    return false;
  Gothic::inst().load(fname);
  return true;
  }

void GameMenu::execCommands(std::string str, bool isClick, KeyCodec::Action hint) {
  if(str.find("EFFECTS ")==0) {
    // menu log
    const char* arg0 = str.data()+std::strlen("EFFECTS ");
    for(uint32_t id=0; id<zenkit::IMenu::item_count; ++id) {
      auto& i = hItems[id];
      if(i.handle != nullptr && i.handle->type==zenkit::MenuItemType::LISTBOX) {
        i.visible = (i.name==arg0);
        if(i.visible && isClick) {
          const uint32_t prev = curItem;
          curItem = id;
          ListViewDialog dlg(*this,i);
          if(dlg.numQuests()==0) {
            curItem = prev;
            return;
            }
          dlg.resize(owner.size());
          dlg.exec();
          curItem = prev;
          }
        }
      }
    }

  if(!isClick)
    return;
  if(str.find("RUN ")==0) {
    const char* what = str.data()+4;
    while(*what==' ')
      ++what;
    for(auto& i:hItems)
      if(i.name==what)
        execSingle(i,0,hint);
    }
  if(str=="SETDEFAULT") {
    setDefaultKeys("KEYSDEFAULT0");
    }
  if(str=="SETALTERNATIVE") {
    setDefaultKeys("KEYSDEFAULT1");
    }
  }

void GameMenu::updateItem(GameMenu::Item &item) {
  auto& it   = item.handle;
  item.value = Gothic::settingsGetI(it->on_chg_set_option_section, it->on_chg_set_option);
  updateSavTitle(item);
  }

void GameMenu::updateSavTitle(GameMenu::Item& sel) {
  if(sel.handle->on_sel_action_s[0]!="SAVEGAME_LOAD" &&
     sel.handle->on_sel_action_s[1]!="SAVEGAME_SAVE")
    return;
  const size_t id = saveSlotId(sel);
  if(id==size_t(-1))
    return;

  const std::string fnameStr = Gothic::inst().saveFileName(id);
  const char*       fname    = fnameStr.c_str();

  if(!FileUtil::exists(TextCodec::toUtf16(fname))) {
    sel.handle->text[0] = "---";
    return;
    }

  SaveGameHeader hdr;
  try {
    RFile     fin(fname);
    Serialize reader(fin);
    reader.setEntry("header");
    reader.read(hdr);
    if(id!=0 || sel.handle->text[0].empty())
      sel.handle->text[0] = hdr.name;
    sel.savHdr = std::move(hdr);

    if(reader.setEntry("priview.png"))
      reader.read(sel.savPriview); // legacy
    else if(reader.setEntry("preview.png"))
      reader.read(sel.savPriview);
    else if(reader.setEntry("preview.jpg"))
      reader.read(sel.savPriview);
    }
  catch(std::bad_alloc&) {
    return;
    }
  catch(std::system_error& e) {
    Log::d(e.what());
    return;
    }
  catch(std::runtime_error&) {
    return;
    }
  }

void GameMenu::updateSavThumb(GameMenu::Item &sel) {
  if(sel.handle->on_sel_action_s[0]!="SAVEGAME_LOAD" &&
     sel.handle->on_sel_action_s[1]!="SAVEGAME_SAVE")
    return;

  if(!implUpdateSavThumb(sel)) {
    set("MENUITEM_LOADSAVE_THUMBPIC",static_cast<Texture2d*>(nullptr));
    set("MENUITEM_LOADSAVE_LEVELNAME_VALUE","");
    set("MENUITEM_LOADSAVE_DATETIME_VALUE", "");
    set("MENUITEM_LOADSAVE_GAMETIME_VALUE", "");
    set("MENUITEM_LOADSAVE_PLAYTIME_VALUE", "");
    }
  }

void GameMenu::updateVideo() {
  set("MENUITEM_VID_DEVICE_CHOICE",     Resources::renderer());
  set("MENUITEM_VID_RESOLUTION_CHOICE", "full|upscale(75%)|upscale(half)");
  }

void GameMenu::setDefaultKeys(std::string_view preset) {
  keyCodec.setDefaultKeys(preset);
  }

bool GameMenu::implUpdateSavThumb(GameMenu::Item& sel) {
  const size_t id = saveSlotId(sel);
  if(id==size_t(-1))
    return false;

  const std::string fnameStr = Gothic::inst().saveFileName(id);
  const char*       fname    = fnameStr.c_str();

  if(!FileUtil::exists(TextCodec::toUtf16(fname)))
    return false;

  const SaveGameHeader& hdr = sel.savHdr;
  char form[64]={};
  Resources::device().waitIdle();
  savThumb = Resources::loadTexturePm(sel.savPriview);

  set("MENUITEM_LOADSAVE_THUMBPIC",       &savThumb);
  set("MENUITEM_LOADSAVE_LEVELNAME_VALUE",hdr.world);

  std::snprintf(form,sizeof(form),"%d.%d.%d - %d:%02d",int(hdr.pcTime.tm_mday),int(hdr.pcTime.tm_mon+1),int(1900+hdr.pcTime.tm_year), int(hdr.pcTime.tm_hour),int(hdr.pcTime.tm_min));
  set("MENUITEM_LOADSAVE_DATETIME_VALUE", form);

  std::snprintf(form,sizeof(form),"%d - %d:%02d",int(hdr.wrldTime.day()),int(hdr.wrldTime.hour()),int(hdr.wrldTime.minute()));
  set("MENUITEM_LOADSAVE_GAMETIME_VALUE", form);

  auto mins = hdr.playTime/(60*1000);
  std::snprintf(form,sizeof(form),"%dh %dmin",int(mins/60),int(mins%60));
  set("MENUITEM_LOADSAVE_PLAYTIME_VALUE", form);
  return true;
  }

size_t GameMenu::saveSlotId(const GameMenu::Item &sel) {
  const char* prefix[2] = {"MENUITEM_LOAD_SLOT", "MENUITEM_SAVE_SLOT"};
  for(auto p:prefix) {
    if(sel.name.find(p)==0){
      size_t off=std::strlen(p);
      size_t id=0;
      for(size_t i=off;i<sel.name.size();++i){
        if('0'<=sel.name[i] && sel.name[i]<='9') {
          id=id*10+size_t(sel.name[i]-'0');
          } else {
          return size_t(-1);
          }
        }
      return id;
      }
    }
  return size_t(-1);
  }

std::string_view GameMenu::strEnum(std::string_view en, int id, std::vector<char> &out) {
  int num=0;

  size_t i=0;
  for(size_t r=0; r<en.size(); ++r)
    if(en[r]=='#'){
      i=r+1;
      break;
      }

  for(;i<en.size();++i){
    size_t b=i;
    for(size_t r=i; r<en.size(); ++r,++i)
      if(en[r]=='|')
        break;

    if(id==num) {
      size_t sz=i-b;
      out.resize(sz+1);
      std::memcpy(&out[0],&en[b],sz);
      out[sz]='\0';
      return out.data();
      }
    ++num;
    }

  for(size_t i=0; i<en.size(); ++i){
    if(en[i]=='#' || en[i]=='|'){
      out.resize(i+1);
      std::memcpy(&out[0],en.data(),i);
      out[i]='\0';
      return out.data();
      }
    }

  return "";
  }

size_t GameMenu::strEnumSize(std::string_view en) {
  if(en.empty())
    return 0;
  size_t cnt = 0;
  for(size_t i=0; i<en.size(); ++i) {
    if(en[i]=='#' || en[i]=='|') {
      cnt += en[i]=='|' ? 2 : 1;
      i++;
      for(;i<en.size();++i) {
        if(en[i]=='|')
          cnt++;
        }
      }
    }
  return cnt;
  }

void GameMenu::set(std::string_view item, const Texture2d *value) {
  for(auto& i:hItems)
    if(i.name==item) {
      i.img = value;
      return;
      }
  }

void GameMenu::set(std::string_view item, const uint32_t value) {
  set(item,string_frm(value));
  }

void GameMenu::set(std::string_view item, const int32_t value) {
  set(item,string_frm(value));
  }

void GameMenu::set(std::string_view item, const int32_t value, const int32_t max) {
  set(item,string_frm(value,"/",max));
  }

void GameMenu::set(std::string_view item, std::string_view value) {
  for(auto& i:hItems)
    if(i.name==item) {
      i.handle->text[0] = value;
      return;
      }
  }

void GameMenu::updateValues() {
  gtime time;
  if(auto w = Gothic::inst().world())
    time = w->time();

  set("MENU_ITEM_PLAYERGUILD","Debugger");
  set("MENU_ITEM_LEVEL","0");
  set("MENUITEM_AUDIO_PROVIDER_CHOICE", "OpenGothic|GothicKit (Experimental)");
  for(auto& i:hItems) {
    if(i.name=="MENU_ITEM_CONTENT_VIEWER") {
      i.visible=false;
      }
    if(i.name=="MENU_ITEM_DAY") {
      i.handle->text[0] = std::to_string(time.day());
      }
    if(i.name=="MENU_ITEM_TIME") {
      char form[64]={};
      std::snprintf(form,sizeof(form),"%d:%02d",int(time.hour()),int(time.minute()));
      i.handle->text[0] = form;
      }
    }

  if(auto s = selectedItem())
    updateSavThumb(*s);

  updateVideo();
  }

void GameMenu::setPlayer(const Npc &pl) {
  auto world = Gothic::inst().world();
  if(world==nullptr)
    return;

  auto& sc    = world->script();
  auto* gilds = sc.findSymbol("TXT_GUILDS");
  auto* tal   = sc.findSymbol("TXT_TALENTS");
  auto* talV  = sc.findSymbol("TXT_TALENTS_SKILLS");

  if(gilds==nullptr || tal==nullptr || talV==nullptr) {
    return;
    }

  set("MENU_ITEM_PLAYERGUILD", gilds->get_string(uint16_t(pl.guild())));

  set("MENU_ITEM_LEVEL",       pl.level());
  set("MENU_ITEM_EXP",         pl.experience());
  set("MENU_ITEM_LEVEL_NEXT",  pl.experienceNext());
  set("MENU_ITEM_LEARN",       pl.learningPoints());

  set("MENU_ITEM_ATTRIBUTE_1", pl.attribute(ATR_STRENGTH));
  set("MENU_ITEM_ATTRIBUTE_2", pl.attribute(ATR_DEXTERITY));
  set("MENU_ITEM_ATTRIBUTE_3", pl.attribute(ATR_MANA),      pl.attribute(ATR_MANAMAX));
  set("MENU_ITEM_ATTRIBUTE_4", pl.attribute(ATR_HITPOINTS), pl.attribute(ATR_HITPOINTSMAX));

  set("MENU_ITEM_ARMOR_11",    pl.protection(PROT_EDGE));
  set("MENU_ITEM_ARMOR_1",     pl.protection(PROT_BLUNT));
  set("MENU_ITEM_ARMOR_2",     pl.protection(PROT_POINT)); // not sure about it
  set("MENU_ITEM_ARMOR_3",     pl.protection(PROT_FIRE));
  set("MENU_ITEM_ARMOR_4",     pl.protection(PROT_MAGIC));

  const bool g2        = Gothic::inst().version().game==2;
  const int  talentMax = g2 ? TALENT_MAX_G2 : TALENT_MAX_G1;
  for(uint16_t i=0; i<talentMax; ++i) {
    auto& str = tal->get_string(i);
    if(str.empty())
      continue;

    const int sk  = pl.talentSkill(Talent(i));
    const int val = g2 ? pl.hitChance(Talent(i)) : pl.talentValue(Talent(i));

    set(string_frm("MENU_ITEM_TALENT_",i,"_TITLE"), str);
    set(string_frm("MENU_ITEM_TALENT_",i,"_SKILL"), strEnum(talV->get_string(i),sk,textBuf));
    set(string_frm("MENU_ITEM_TALENT_",i),          string_frm(val,"%"));
    }

  if(isNbStatus()) {
    // the values: the scripts of NB fill them for the window of the plugin (RefreshStatusMenuData)
    auto* halt = sc.findSymbol("BHALTHERO");
    const int32_t haltPrev = (halt!=nullptr && halt->type()==zenkit::DaedalusDataType::INT) ? halt->get_int() : 0;
    const size_t refresh = sc.findSymbolIndex("REFRESHSTATUSMENUDATA");
    if(refresh!=size_t(-1)) {
      try {
        sc.invokeState(const_cast<Npc*>(&pl),nullptr,nullptr,ScriptFn(refresh));
        }
      catch(const std::exception& e) {
        Tempest::Log::e("NB status: ",e.what());
        }
      }
    if(halt!=nullptr && halt->type()==zenkit::DaedalusDataType::INT)
      halt->set_int(haltPrev);  // the plugin lets the hero go when the window is closed

    auto str = [&](const char* name) -> std::string {
      if(name==nullptr)
        return std::string();
      auto* v = sc.findSymbol(name);
      if(v==nullptr || v->type()!=zenkit::DaedalusDataType::STRING)
        return std::string();
      return v->get_string();
      };
    auto intVal = [&](std::string_view name) -> int32_t {
      uint16_t idx = 0;
      const auto br = name.find('[');
      if(br!=std::string_view::npos) {
        idx  = uint16_t(std::atoi(std::string(name.substr(br+1)).c_str()));   // NB fix 247: an element of an array
        name = name.substr(0,br);
        }
      auto* v = sc.findSymbol(name);
      return (v!=nullptr && v->type()==zenkit::DaedalusDataType::INT && idx<v->count()) ? v->get_int(idx) : 0;
      };
    auto engine = [&](std::string_view k) -> std::string {
      if(k=="guild")   return gilds->get_string(uint16_t(pl.guild()));
      if(k=="level")   return std::to_string(pl.level());
      if(k=="expnext") return std::to_string(pl.experience())+"/"+std::to_string(pl.experienceNext());
      if(k=="tonext")  return std::to_string(std::max<int64_t>(0,int64_t(pl.experienceNext())-int64_t(pl.experience())));
      if(k=="playtime") {
        uint64_t sec = 0;
        if(auto* w = Gothic::inst().world())
          sec = w->gameSession().playTime()/1000;
        char buf[32];
        std::snprintf(buf,sizeof(buf),"%llu:%02u:%02u",(unsigned long long)(sec/3600),unsigned((sec/60)%60),unsigned(sec%60));
        return buf;
        }
      if(k=="quests")  return std::to_string(GameMenu::numQuests(Gothic::inst().questLog(),QuestStat::NbDone));
      if(k=="exp")     return std::to_string(pl.experience());
      if(k=="next")    return std::to_string(pl.experienceNext());
      if(k=="lp")      return std::to_string(pl.learningPoints());
      if(k=="str")     return std::to_string(pl.attribute(ATR_STRENGTH));
      if(k=="dex")     return std::to_string(pl.attribute(ATR_DEXTERITY));
      if(k=="mana")    return std::to_string(pl.attribute(ATR_MANA))+"/"+std::to_string(pl.attribute(ATR_MANAMAX));
      if(k=="hp")      return std::to_string(pl.attribute(ATR_HITPOINTS))+"/"+std::to_string(pl.attribute(ATR_HITPOINTSMAX));
      if(k=="stamina") return std::to_string(intVal("ATR_STAMINA"))+"/"+std::to_string(intVal("ATR_STAMINA_MAX")*10); // NB keeps it x10
      if(k.size()==2 && k[0]=='t')
        return std::to_string(pl.hitChance(Talent(k[1]-'0')))+"%";
      if(k=="pedge")   return std::to_string(pl.protection(PROT_EDGE));
      if(k=="pblunt")  return std::to_string(pl.protection(PROT_BLUNT));
      if(k=="ppoint")  return std::to_string(pl.protection(PROT_POINT));
      if(k=="pfire")   return std::to_string(pl.protection(PROT_FIRE));
      if(k=="pmagic")  return std::to_string(pl.protection(PROT_MAGIC));
      return std::string();
      };
    auto meaningful = [](const std::string& v) {
      return !v.empty() && v!=" " && v!="-";
      };

    // the language from the texts of the game itself (the names of the talents, the guilds)
    if(!nbStatusPolish && (nbHasPolishLetters(tal->get_string(1)) || nbHasPolishLetters(tal->get_string(2)) ||
                           nbHasPolishLetters(str("SSTATUSPOTIONS")) || nbHasPolishLetters(str("SSTATUSTRAPS"))))
      nbStatusPolish = true;

    nbStatData.clear();
    nbStatLevel = int(pl.level());
    for(auto& tab:nbStatTabs()) {
      std::vector<NbStatLine> lines;
      bool any = false;
      for(auto& r:tab.rows) {
        NbStatLine l;
        if(r.kind=='H') {
          l.header = true;
          l.label  = r.label;
          if(l.label.size()>1 && l.label[0]=='@') {
            l.label = str(l.label.c_str()+1);
            while(!l.label.empty() && (l.label.back()==' ' || l.label.back()==':'))
              l.label.pop_back();
            }
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='B') {   // an empty row
          lines.push_back(NbStatLine());
          continue;
          }
        if(r.kind=='N') {   // a text of the scripts in the middle of the page
          l.label = str(r.a);
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='W') {   // a number of the scripts, the label as it is
          l.label = r.label;
          if(l.label.size()>1 && l.label[0]=='@')
            l.label = str(l.label.c_str()+1);
          l.value = std::to_string(intVal(r.a));
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='V') {   // two strings of the scripts: "a/b"
          l.label = r.label;
          l.value = str(r.a)+"/"+str(r.b);
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='X' || r.kind=='Y') {
          // NB fix 257: "used/created/all bonuses" (X, b = "CREATEDVAR:bonus per use") and "used/all bonuses" (Y, b = bonus per use)
          l.label = r.label;
          const int32_t used = intVal(r.a);
          std::string_view bs = r.b!=nullptr ? std::string_view(r.b) : std::string_view();
          const auto colon = bs.find(':');
          const int32_t per = std::atoi(std::string(colon==std::string_view::npos ? bs : bs.substr(colon+1)).c_str());
          if(r.kind=='X') {
            const std::string cr = colon==std::string_view::npos ? std::string() : std::string(bs.substr(0,colon));
            l.value = std::to_string(used)+"/"+std::to_string(cr.empty() ? 0 : intVal(cr))+"/"+std::to_string(used*per);
            } else
            l.value = std::to_string(used)+"/"+std::to_string(used*per);
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='K') {   // a recipe: known or not
          l.label = r.label;
          l.value = intVal(r.a)>0 ? "uczony" : "-";
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='D') {   // a value of the engine / the base of the scripts
          l.label = r.label;
          l.value = engine(r.a);
          const std::string b = str(r.b);
          if(meaningful(b))
            l.value += "/"+b;
          if(l.value.empty())
            l.value = "-";
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='T' || r.kind=='U') {   // two columns: the value and the word of the scripts (the colour of the circle)
          l.label = r.label;
          l.value = r.kind=='T' ? engine(r.a) : str(r.a);
          if(!meaningful(l.value))
            l.value = "-";
          const std::string b = str(r.b);
          if(meaningful(b))
            l.extra = b;
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='L') {
          // NB fix 256: value / (multiplier * chapter)
          l.label = r.label;
          l.value = std::to_string(intVal(r.a))+"/"+std::to_string(std::atoi(r.b)*std::max<int32_t>(1,intVal("KAPITEL")));
          lines.push_back(std::move(l));
          continue;
          }
        if(r.kind=='C' || r.kind=='I') {
          // NB fix 247: a counter of the scripts (the used potions, tablets, kills); 'C' is hidden while it is 0
          const int32_t cv = intVal(r.a);
          if(r.kind=='C' && cv<=0)
            continue;
          l.label = r.label;
          if(l.label.size()>1 && l.label[0]=='@')
            l.label = str(l.label.c_str()+1);
          while(!l.label.empty() && (l.label.back()==' ' || l.label.back()==':'))
            l.label.pop_back();
          l.value = std::to_string(cv);
          lines.push_back(std::move(l));
          if(r.kind=='C')
            any = true;
          continue;
          }
        if(r.kind=='F') {
          // NB fix 246: an achievement of the plugin: the flag of the scripts is set (RX_AW_BambooSliceCounter: -1)
          // and the name comes from the text of the scripts ("Zdobyto osiagniecie: 'Name'" -> Name)
          const int32_t fv = intVal(r.a);
          const bool    on = std::string_view(r.a)=="RX_AW_BAMBOOSLICECOUNTER" ? fv==-1 : fv>0;
          if(!on)
            continue;
          std::string v = r.b[0]=='=' ? std::string(r.b+1) : str(r.b);
          // NB fix 258: the PC shows the name in quotes ('Name')
          const auto q1 = v.find('\''), q2 = v.rfind('\'');
          if(q1!=std::string::npos && q2>q1)
            v = v.substr(q1,q2-q1+1); else
          if(q1!=std::string::npos)
            v = v.substr(q1)+"'"; else
          if(!v.empty())
            v = "'"+v+"'";
          if(v.empty())
            continue;
          l.label = v;
          lines.push_back(std::move(l));
          any = true;
          continue;
          }
        if(r.kind=='A') {
          // an achievement: the scripts write "- Name" when it is done
          std::string v = str(r.a);
          if(v.rfind("- ",0)==0)
            v = v.substr(2);
          if(v.empty())
            continue;
          l.label = v;
          lines.push_back(std::move(l));
          any = true;
          continue;
          }
        l.label = r.label;
        if(l.label.size()>1 && l.label[0]=='@')
          l.label = str(l.label.c_str()+1);   // the label is a text of the scripts
        std::string v = r.kind=='E' ? engine(r.a) : str(r.a);
        std::string b = str(r.b);
        if(r.kind=='E' && r.b!=nullptr && std::string_view(r.b).rfind("SREAL",0)==0) {
          if(meaningful(b))
            v += std::string(" (") + (nbStatusPolish ? "baza " : "base ") + b + ")";
          } else
        if(meaningful(b)) {
          if(!meaningful(v))
            v = b; else
            v += " ("+b+")";
          }
        if(v.empty())
          v = "-";
        l.value = std::move(v);
        lines.push_back(std::move(l));
        }
      if(!tab.rows.empty() && (tab.rows.back().kind=='A' || tab.rows.back().kind=='F' || tab.rows.back().kind=='C') && !any) {
        NbStatLine l;
        l.label = nbStatusPolish ? "Brak" : "None";
        lines.push_back(std::move(l));
        }
      nbStatData.push_back(std::move(lines));
      }
    // the tabs of the scripts joined in the five shields of the panel
    nbStatGroups.clear();
    for(auto& grp:nbStatGroupTabs()) {
      std::vector<NbStatLine> out;
      for(size_t t:grp) {
        if(t>=nbStatData.size())
          continue;
        if(!nbStatData[t].empty() && !nbStatData[t].front().header) {
          NbStatLine h;
          h.header = true;
          h.label  = nbStatusPolish ? nbStatTabs()[t].pl : nbStatTabs()[t].en;
          out.push_back(std::move(h));
          }
        for(auto& l:nbStatData[t])
          out.push_back(l);
        }
      nbStatGroups.push_back(std::move(out));
      }
    }

  if(statusMenu) {
    // the mods of Ikarus and LeGo add to the status screen (CoM: the base values, the experience, the armor)
    sc.dmaStatusScreen(true);
    for(auto& t:sc.dmaTakeMenuTexts())
      set(t.first,t.second);
    }
  }
