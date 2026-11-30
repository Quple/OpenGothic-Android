#include "menutranslate.h"

#include <zenkit/addon/daedalus.hh>

#include <algorithm>
#include <cctype>
#include <cstring>

#include "gothic.h"

namespace {

struct Entry {
  const char* name;
  const char* en;
  const char* pl;
  const char* ru;
  };

// the texts are UTF-8 here, they are written in the code page of the fonts of the game; "|" separates the values of a choice
const Entry table[] = {
  {"MENUITEM_MAIN_NEWGAME",        "New game",          "Nowa gra",             "Новая игра"},
  {"MENUITEM_MAIN_SAVEGAME_LOAD",  "Load",              "Wczytaj",              "Загрузить"},
  {"MENUITEM_MAIN_SAVEGAME_SAVE",  "Save",              "Zapisz",               "Сохранить"},
  {"MENUITEM_MAIN_RESUME",         "Resume",            "Wznów",                "Продолжить"},
  {"MENUITEM_MAIN_OPTIONS",        "Options",           "Opcje",                "Настройки"},
  {"MENUITEM_MAIN_INTRO",          "Intro",             "Wprowadzenie",         "Вступление"},
  {"MENUITEM_MAIN_CREDITS",        "Credits",           "Twórcy gry",           "Авторы"},
  {"MENUITEM_MAIN_EXIT",           "Exit",              "Wyjdź",                "Выход"},
  {"MENUITEM_LEAVE_GAME_HEADLINE", "Do you really want to quit?", "Na pewno chcesz wyjść?", "Действительно выйти?"},
  {"MENUITEM_LEAVE_GAME_YES",      "Yes",               "Tak",                  "Да"},
  {"MENUITEM_LEAVE_GAME_NO",       "No",                "Nie",                  "Нет"},

  {"MENUITEM_OPT_HEADING",         "OPTIONS",           "OPCJE",                "НАСТРОЙКИ"},
  {"MENUITEM_OPT_GAME",            "Game",              "Gra",                  "Игра"},
  {"MENUITEM_OPT_GRAPHICS",        "Graphics",          "Grafika",              "Графика"},
  {"MENUITEM_OPT_VIDEO",           "Video",             "Obraz",                "Изображение"},
  {"MENUITEM_OPT_AUDIO",           "Sound",             "Dźwięk",               "Звук"},
  {"MENUITEM_OPT_CONTROLS",        "Controls",          "Sterowanie",           "Управление"},
  {"MENUITEM_OPT_EXT",             "Advanced",          "Zaawansowane",         "Дополнительно"},
  {"MENUITEM_OPT_BACK",            "Back",              "Wróć",                 "Назад"},
  {"MENUITEM_PERF",                "Performance/quality","Wydajność/jakość",    "Скорость/качество"},
  {"MENUITEM_PERF_CHOICE",         "Custom#Performance|Medium quality|High quality", "Własne#Wydajność|Średnia jakość|Wysoka jakość",
                                   "Свои#Скорость|Среднее качество|Высокое качество"},

  {"MENUITEM_GAME_HEADLINE",       "GAME SETTINGS",     "USTAWIENIA GRY",       "НАСТРОЙКИ ИГРЫ"},
  {"MENUITEM_GAME_SUB_TITLES",     "Subtitles",         "Napisy",               "Субтитры"},
  {"MENUITEM_GAME_SUB_TITLES_CHOICE","No|Yes",          "Nie|Tak",              "Нет|Да"},
  {"MENUITEM_GAME_ANIMATE_WINDOWS","Animated windows",  "Animowane okna",       "Анимация окон"},
  {"MENUITEM_GAME_ANIMATE_WINDOWS_CHOICE","No|Yes",     "Nie|Tak",              "Нет|Да"},
  {"MENUITEM_GAME_FIGHTFOCUS",     "Target marking",    "Oznaczanie celów",     "Метка цели"},
  {"MENUITEM_GAME_FIGHTFOCUS_CHOICE","No|Box|Highlight|Both", "Nie|Okienko|Podświetlenie|Oba", "Нет|Рамка|Подсветка|Оба"},
  {"MENUITEM_GAME_INTERACTFOCUS",  "Highlight objects", "Podświetlanie obiektów","Подсветка предметов"},
  {"MENUITEM_GAME_INTERACTFOCUS_CHOICE","No|Yes",       "Nie|Tak",              "Нет|Да"},
  {"MENUITEM_GAME_LOOKAROUND_INVERSE","Invert camera",  "Odwrócona kamera",     "Инверсия камеры"},
  {"MENUITEM_GAME_LOOKAROUND_INVERSE_CHOICE","No|Yes",  "Nie|Tak",              "Нет|Да"},
  {"MENUITEM_GAME_OLDCONTROLS",    "Gothic 1 controls", "Sterowanie z Gothic I","Управление Gothic 1"},
  {"MENUITEM_GAME_OLDCONTROLS_CHOICE","No|Yes",         "Nie|Tak",              "Нет|Да"},
  {"MENUITEM_GAME_BLOOD",          "Blood",             "Krew",                 "Кровь"},
  {"MENUITEM_GAME_BLOOD_CHOICE",   "None|Little|More|A lot", "Brak|Mało|Więcej|Dużo", "Нет|Мало|Больше|Много"},
  {"MENUITEM_GAME_BACK",           "Back",              "Wróć",                 "Назад"},

  {"MENUITEM_GRA_HEADLINE",        "GRAPHICS",          "USTAWIENIA GRAFIKI",   "ГРАФИКА"},
  {"MENUITEM_GRA_TEXQUAL",         "Textures",          "Tekstury",             "Текстуры"},
  {"MENUITEM_GRA_MODEL_DETAIL",    "Models",            "Modele",               "Модели"},
  {"MENUITEM_GRA_SIGHT",           "View distance",     "Zasięg widzenia",      "Дальность обзора"},
  {"MENUITEM_GRA_SKY_EFFECTS",     "Sky",               "Niebo",                "Небо"},
  {"MENUITEM_GRA_SKY_EFFECTS_CHOICE","No|Yes",          "Nie|Tak",              "Нет|Да"},
  {"MENUITEM_GRA_BACK",            "Back",              "Wróć",                 "Назад"},

  {"MENUITEM_VID_HEADLINE",        "VIDEO",             "USTAWIENIA OBRAZU",    "ИЗОБРАЖЕНИЕ"},
  {"MENUITEM_VID_DEVICE",          "Graphics card",     "Karta graficzna",      "Видеокарта"},
  {"MENUITEM_VID_RESOLUTION",      "Resolution",        "Rozdzielczość",        "Разрешение"},
  {"MENUITEM_VID_BRIGHTNESS",      "Brightness",        "Jasność",              "Яркость"},
  {"MENUITEM_VID_CONTRAST",        "Contrast",          "Kontrast",             "Контраст"},
  {"MENUITEM_VID_GAMMA",           "Gamma",             "Gamma",                "Гамма"},
  {"MENUITEM_VID_BACK",            "Back",              "Wróć",                 "Назад"},

  {"MENUITEM_AUDIO_HEADLINE",      "SOUND",             "USTAWIENIA DŹWIĘKU",   "ЗВУК"},
  {"MENUITEM_AUDIO_SFXVOL",        "Effects and speech","Efekty i mowa",        "Эффекты и речь"},
  {"MENUITEM_AUDIO_MUSICVOL",      "Music volume",      "Głośność muzyki",      "Громкость музыки"},
  {"MENUITEM_AUDIO_MUSIC",         "Music",             "Muzyka",               "Музыка"},
  {"MENUITEM_AUDIO_MUSIC_CHOICE",  "Off|On",            "Wył.|Wł.",             "Выкл.|Вкл."},
  {"MENUITEM_AUDIO_PROVIDER",      "Sound driver",      "Sterownik dźwięku",    "Звуковой драйвер"},
  {"MENUITEM_AUDIO_SPEEKER",       "Speakers",          "Głośniki",             "Колонки"},
  {"MENUITEM_AUDIO_REVERB",        "Reverb",            "Pogłos",               "Реверберация"},
  {"MENUITEM_AUDIO_REVERB_SPEECH", "Speech reverb",     "Pogłos mowy",          "Реверберация речи"},
  {"MENUITEM_AUDIO_SAMPLERATE",    "Sample rate",       "Próbkowanie",          "Частота"},
  {"MENUITEM_AUDIO_BACK",          "Back",              "Wróć",                 "Назад"},

  {"MENUITEM_EXT_HEADLINE",        "ADVANCED",          "KONFIGURACJA ZAAWANSOWANA", "ДОПОЛНИТЕЛЬНО"},
  {"MENUITEM_EXT_FFT",             "Waves",             "Fale",                 "Волны"},
  {"MENUITEM_EXT_WATERFADE",       "Clear water",       "Przezroczystość wody", "Прозрачность воды"},
  {"MENUITEM_EXT_OBJWIND",         "Wind",              "Wiatr",                "Ветер"},
  {"MENUITEM_EXT_CLOUDSHADOW",     "Cloud shadows",     "Cienie chmur",         "Тени облаков"},
  {"MENUITEM_EXT_AMBIENTPFX",      "Ambient effects",   "Efekty otoczenia",     "Эффекты окружения"},
  {"MENUITEM_EXT_ENVMAP",          "Reflections",       "Odbicia",              "Отражения"},
  {"MENUITEM_EXT_RADIALFOG",       "Fog",               "Mgła",                 "Туман"},
  {"MENUITEM_EXT_BACK",            "Back",              "Wróć",                 "Назад"},

  {"MENUITEM_MSENSITIVITY",        "Mouse sensitivity", "Czułość myszy",        "Чувствительность мыши"},
  {"MENUITEM_CHG_KEYS_BACK",       "Back",              "Wróć",                 "Назад"},
  };

// the two-value choices of the advanced options: "Nie|Tak" of the scripts, the first value is "no"
const char* yesNo[] = {
  "MENUITEM_EXT_FFT_CHOICE", "MENUITEM_EXT_WATERFADE_CHOICE", "MENUITEM_EXT_OBJWIND_CHOICE", "MENUITEM_EXT_CLOUDSHADOW_CHOICE",
  "MENUITEM_EXT_AMBIENTPFX_CHOICE", "MENUITEM_EXT_ENVMAP_CHOICE", "MENUITEM_EXT_RADIALFOG_CHOICE", "MENUITEM_AUDIO_REVERB_CHOICE",
  "MENUITEM_M_CHOICE",
  };

bool cyrillicGame = false;
bool polishGame   = false;

bool isYesNoChoice(std::string_view name) {
  for(auto* c:yesNo)
    if(name==c)
      return true;
  return false;
  }

/// the first value of a choice says "no" (G1 has "wl.|wyl." for the reverb: then the order is the other one and it is left alone)
bool startsWithNo(const std::string& text) {
  std::string first = text.substr(0,text.find('|'));
  for(auto& c:first)
    c = char(std::tolower(uint8_t(c)));
  static const char* no[] = {"nie","nein","no","non","wy\xb3.","aus","off","\xed\xe5\xf2"};
  for(auto* n:no)
    if(first==n)
      return true;
  return false;
  }

/// the next code point of an UTF-8 text
uint32_t nextChar(std::string_view s, size_t& i) {
  const uint8_t c = uint8_t(s[i++]);
  if(c<0x80)
    return c;
  int      n = (c>=0xF0) ? 3 : (c>=0xE0) ? 2 : 1;
  uint32_t v = c & (0x3F>>n);
  while(n-->0 && i<s.size())
    v = (v<<6) | (uint8_t(s[i++]) & 0x3F);
  return v;
  }

}

MenuTranslate::Lang MenuTranslate::language() {
  const int v = Gothic::settingsGetI("GAME","menuLanguage");
  if(v<0 || v>3)
    return Game;
  return Lang(v);
  }

void MenuTranslate::setLanguage(Lang l) {
  Gothic::settingsSetI("GAME","menuLanguage",int(l));
  Gothic::flushSettings();
  }

MenuTranslate::Lang MenuTranslate::next(Lang l) {
  Lang n = Lang((int(l)+1)%4);
  if(n==Russian && !cyrillicGame)
    n = Game;
  return n;
  }

const char* MenuTranslate::label(Lang l) {
  switch(l) {
    case English: return "EN";
    case Polish:  return "PL";
    case Russian: return "RU";
    case Game:    break;
    }
  return polishGame ? "GRA" : "GAME";
  }

void MenuTranslate::learnFonts(std::string_view text) {
  // Russian texts are almost all bytes of the upper half (CP1251), Polish ones mostly ASCII with a few letters of CP1250
  int high = 0, ascii = 0;
  for(char ch:text) {
    const uint8_t c = uint8_t(ch);
    if(c>=0xC0)
      ++high;
    else if((c>='a' && c<='z') || (c>='A' && c<='Z'))
      ++ascii;
    if(c==0xB3 || c==0xB9 || c==0xEA || c==0x9C || c==0x9F || c==0xBF || c==0xF1 || c==0xE6 || c==0xA3)
      polishGame = true;
    }
  if(high>=3 && high>ascii)
    cyrillicGame = true;
  }

std::string MenuTranslate::encode(std::string_view utf8, Lang l) {
  // the Polish letters: CP1250 for a Polish game, without the accents for the others; Cyrillic: CP1251
  static const struct { uint32_t cp; char cp1250; char plain; } pl[] = {
    {0x0105,char(0xB9),'a'},{0x0107,char(0xE6),'c'},{0x0119,char(0xEA),'e'},{0x0142,char(0xB3),'l'},{0x0144,char(0xF1),'n'},
    {0x00F3,char(0xF3),'o'},{0x015B,char(0x9C),'s'},{0x017A,char(0x9F),'z'},{0x017C,char(0xBF),'z'},
    {0x0104,char(0xA5),'A'},{0x0106,char(0xC6),'C'},{0x0118,char(0xCA),'E'},{0x0141,char(0xA3),'L'},{0x0143,char(0xD1),'N'},
    {0x00D3,char(0xD3),'O'},{0x015A,char(0x8C),'S'},{0x0179,char(0x8F),'Z'},{0x017B,char(0xAF),'Z'},
    };
  std::string ret;
  for(size_t i=0; i<utf8.size();) {
    const uint32_t c = nextChar(utf8,i);
    if(c<0x80) {
      ret.push_back(char(c));
      continue;
      }
    if(l==Russian) {
      if(c>=0x0410 && c<=0x044F) ret.push_back(char(0xC0+(c-0x0410)));
      else if(c==0x0401)         ret.push_back(char(0xA8));
      else if(c==0x0451)         ret.push_back(char(0xB8));
      else                       ret.push_back('?');
      continue;
      }
    char out = '?';
    for(auto& p:pl)
      if(p.cp==c)
        out = polishGame ? p.cp1250 : p.plain;
    ret.push_back(out);
    }
  return ret;
  }

void MenuTranslate::apply(std::string_view itemName, zenkit::IMenuItem& item) {
  learnFonts(item.text[0]);
  const Lang l = language();
  if(l==Game || (l==Russian && !cyrillicGame))
    return;

  const char* text = nullptr;
  for(auto& e:table)
    if(itemName==e.name) {
      text = (l==English) ? e.en : (l==Polish) ? e.pl : e.ru;
      break;
      }
  if(text==nullptr && isYesNoChoice(itemName)) {
    // the values keep their order: "Nie|Tak" of the scripts is "No|Yes" (two values only: the choices with more are in the table)
    if(std::count(item.text[0].begin(),item.text[0].end(),'|')==1 && startsWithNo(item.text[0]))
      text = (l==English) ? "No|Yes" : (l==Polish) ? "Nie|Tak" : "Нет|Да";
    }
  if(text==nullptr)
    return;
  item.text[0] = encode(text,l);
  // the line of the help under the menu is in the language of the game: it is dropped rather than shown in another language
  item.text[1].clear();
  }
