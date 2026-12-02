#include "i18n.h"

#include <windows.h>

namespace micpick::gui {
namespace {

struct Entry {
    const wchar_t* en;
    const wchar_t* ru;
    const wchar_t* uz;
};

// Order must match enum class Str. {} placeholders use std::format syntax.
constexpr Entry kTable[] = {
    {L"Low latency", L"Низкая задержка", L"Past kechikish"},
    {L"Balanced", L"Баланс", L"Muvozanat"},
    {L"High quality", L"Высокое качество", L"Yuqori sifat"},
    {L"Open MicPick", L"Открыть MicPick", L"MicPick ni ochish"},
    {L"Start microphone", L"Включить микрофон", L"Mikrofonni yoqish"},
    {L"Stop microphone", L"Выключить микрофон", L"Mikrofonni oʻchirish"},
    {L"Exit", L"Выход", L"Chiqish"},
    {L"About MicPick", L"О программе MicPick", L"MicPick haqida"},
    {L"MicPick {}\n\nUse your Android phone as a wireless microphone over Bluetooth.\nWorks fully offline: Bluetooth Classic (RFCOMM) only, no Wi-Fi, no internet.\n\nProtocol version 1.",
     L"MicPick {}\n\nИспользуйте телефон Android как беспроводной микрофон через Bluetooth.\nРаботает полностью офлайн: только Bluetooth Classic (RFCOMM), без Wi-Fi и интернета.\n\nВерсия протокола 1.",
     L"MicPick {}\n\nAndroid telefoningizni Bluetooth orqali simsiz mikrofon sifatida ishlating.\nToʻliq oflayn ishlaydi: faqat Bluetooth Classic (RFCOMM), Wi-Fi va internetsiz.\n\nProtokol versiyasi 1."},
    {L"Phone connected", L"Телефон подключён", L"Telefon ulandi"},
    {L"Phone disconnected", L"Телефон отключён", L"Telefon uzildi"},
    {L"{} will reconnect automatically.", L"{} переподключится автоматически.", L"{} avtomatik qayta ulanadi."},
    {L"MicPick is still running", L"MicPick продолжает работать", L"MicPick ishlashda davom etmoqda"},
    {L"It keeps receiving audio in the background. Right-click the tray icon to exit.",
     L"Звук продолжает приниматься в фоне. Для выхода щёлкните правой кнопкой по значку в трее.",
     L"Ovoz fonda qabul qilinmoqda. Chiqish uchun traydagi belgini oʻng tugma bilan bosing."},
    {L"Record received audio to WAV", L"Записывать звук в WAV", L"Qabul qilingan ovozni WAV ga yozish"},
    {L"Open recordings folder", L"Открыть папку записей", L"Yozuvlar papkasini ochish"},
    {L"Remove low rumble (80 Hz high-pass)", L"Убрать низкий гул (фильтр 80 Гц)", L"Past guvillashni olib tashlash (80 Hz filtr)"},
    {L"Mic boost", L"Усиление микрофона", L"Mikrofon kuchaytirish"},
    {L"Off (0 dB)", L"Выкл. (0 дБ)", L"Oʻchiq (0 dB)"},
    {L"+{} dB", L"+{} дБ", L"+{} dB"},
    {L"  (default)", L"  (по умолчанию)", L"  (standart)"},
    {L"Keep running in the tray when closed", L"Сворачивать в трей при закрытии", L"Yopilganda trayda ishlashda davom etish"},
    {L"Bluetooth settings…", L"Настройки Bluetooth…", L"Bluetooth sozlamalari…"},
    {L"About MicPick", L"О программе MicPick", L"MicPick haqida"},
    {L"Show tutorial", L"Показать обучение", L"Qoʻllanmani koʻrsatish"},
    {L"Language", L"Язык", L"Til"},
    {L"System default", L"Как в системе", L"Tizim tili"},
    {L"Any paired phone", L"Любой сопряжённый телефон", L"Istalgan juftlangan telefon"},
    {L"Pair a new phone…", L"Сопрячь новый телефон…", L"Yangi telefonni juftlash…"},
    {L"  (only this phone)", L"  (только этот телефон)", L"  (faqat shu telefon)"},
    {L"MicPick — starting", L"MicPick — запуск", L"MicPick — ishga tushmoqda"},
    {L"MicPick — Bluetooth is off", L"MicPick — Bluetooth выключен", L"MicPick — Bluetooth oʻchiq"},
    {L"MicPick — waiting for phone", L"MicPick — ожидание телефона", L"MicPick — telefon kutilmoqda"},
    {L"MicPick — {} connected", L"MicPick — {} подключён", L"MicPick — {} ulandi"},
    {L"MicPick — live from {}", L"MicPick — звук с {}", L"MicPick — {} dan jonli ovoz"},
    {L"Virtual mic: driver not installed", L"Виртуальный микрофон: драйвер не установлен", L"Virtual mikrofon: drayver oʻrnatilmagan"},
    {L"Virtual mic blocked by Secure Boot", L"Микрофон заблокирован Secure Boot", L"Virtual mikrofonni Secure Boot toʻsmoqda"},
    {L"Virtual mic needs Windows test mode", L"Микрофону нужен тестовый режим Windows", L"Virtual mikrofonga test rejimi kerak"},
    {L"Virtual mic: driver found but cannot be opened", L"Виртуальный микрофон: драйвер не открывается", L"Virtual mikrofon: drayverni ochib boʻlmadi"},
    {L"Virtual mic ready  ·  no app is recording", L"Виртуальный микрофон готов  ·  запись не идёт", L"Virtual mikrofon tayyor  ·  hech bir ilova yozmayapti"},
    {L"Virtual mic in use  ·  buffer {:.0f} ms", L"Виртуальный микрофон используется  ·  буфер {:.0f} мс", L"Virtual mikrofon ishlatilmoqda  ·  bufer {:.0f} ms"},
    {L"Using VB-CABLE  ·  select \u201cCABLE Output\u201d", L"Работает VB-CABLE  ·  выберите «CABLE Output»", L"VB-CABLE ishlamoqda  ·  «CABLE Output»ni tanlang"},
    {L"Turn off Secure Boot to use MicPick Microphone", L"Отключите Secure Boot, чтобы работал MicPick Microphone", L"Secure Boot oʻchirilsa, MicPick Microphone ishlaydi"},
    {L"Turn on Windows test mode to use MicPick Microphone", L"Включите тестовый режим Windows для MicPick Microphone", L"Test rejimi yoqilsa, MicPick Microphone ishlaydi"},
    {L"Or use VB-CABLE instead:", L"Или используйте VB-CABLE:", L"Yoki VB-CABLE ishlating:"},
    {L"Download", L"Скачать", L"Yuklab olish"},
    {L"Starting…", L"Запуск…", L"Ishga tushmoqda…"},
    {L"Preparing the Bluetooth receiver", L"Подготовка приёмника Bluetooth", L"Bluetooth qabul qilgich tayyorlanmoqda"},
    {L"Bluetooth is off", L"Bluetooth выключен", L"Bluetooth oʻchiq"},
    {L"Click here to open Bluetooth settings", L"Нажмите, чтобы открыть настройки Bluetooth", L"Bluetooth sozlamalarini ochish uchun shu yerni bosing"},
    {L"Waiting for your phone", L"Ожидание телефона", L"Telefoningiz kutilmoqda"},
    {L"Open MicPick on the phone and tap Connect", L"Откройте MicPick на телефоне и нажмите «Подключить»", L"Telefonda MicPick ni oching va «Ulanish»ni bosing"},
    {L"RFCOMM channel {}", L"канал RFCOMM {}", L"RFCOMM kanal {}"},
    {L"Connected  ·  microphone is off", L"Подключено  ·  микрофон выключен", L"Ulandi  ·  mikrofon oʻchiq"},
    {L"Live  ·  receiving audio", L"В эфире  ·  идёт приём звука", L"Jonli efir  ·  ovoz qabul qilinmoqda"},
    {L"in-memory link", L"внутренний канал", L"ichki aloqa"},
    {L"app {}", L"приложение {}", L"ilova {}"},
    {L"Good", L"Хорошо", L"Yaxshi"},
    {L"Fair", L"Средне", L"Oʻrtacha"},
    {L"Poor", L"Плохо", L"Yomon"},
    {L"INPUT LEVEL", L"УРОВЕНЬ ВХОДА", L"KIRISH DARAJASI"},
    {L"No audio", L"Нет звука", L"Ovoz yoʻq"},
    {L"peak {:.1f} dBFS   ·   rms {:.1f} dBFS", L"пик {:.1f} dBFS   ·   rms {:.1f} dBFS", L"choʻqqi {:.1f} dBFS   ·   rms {:.1f} dBFS"},
    {L"   ·   recording {}", L"   ·   запись {}", L"   ·   yozilmoqda {}"},
    {L"SAMPLE RATE", L"ЧАСТОТА", L"CHASTOTA"},
    {L"16-bit · mono", L"16 бит · моно", L"16-bit · mono"},
    {L"16-bit · stereo", L"16 бит · стерео", L"16-bit · stereo"},
    {L"BITRATE", L"БИТРЕЙТ", L"BITREYT"},
    {L"nominal {:.0f}", L"номинал {:.0f}", L"nominal {:.0f}"},
    {L"LATENCY", L"ЗАДЕРЖКА", L"KECHIKISH"},
    {L"p95 {:.0f} ms · measured", L"p95 {:.0f} мс · измерено", L"p95 {:.0f} ms"},
    {L"synchronising clocks…", L"синхронизация часов…", L"soatlar sinxronlanmoqda…"},
    {L"PACKET LOSS", L"ПОТЕРИ ПАКЕТОВ", L"PAKET YOʻQOTISH"},
    {L"{} lost in total", L"всего потеряно {}", L"jami {} ta yoʻqotildi"},
    {L"ROUND TRIP", L"ПРИЁМ-ПЕРЕДАЧА", L"BORIB-KELISH"},
    {L"best of last 8 pings", L"лучший из 8 пингов", L"eng yaxshi ping"},
    {L"PACKETS", L"ПАКЕТЫ", L"PAKETLAR"},
    {L"{:.0f} ms frames", L"кадры по {:.0f} мс", L"{:.0f} ms kadrlar"},
    {L"kHz", L"кГц", L"kHz"},
    {L"kbit/s", L"кбит/с", L"kbit/s"},
    {L"ms", L"мс", L"ms"},
    {L"/s", L"/с", L"/s"},
    {L"Quality", L"Качество", L"Sifat"},
    {L"Listen", L"Слушать", L"Eshitish"},
    {L"Off", L"Выкл.", L"Oʻchiq"},
    {L"Mic", L"Микрофон", L"Mikrofon"},
    {L"Phone", L"Телефон", L"Telefon"},
    {L"Both", L"Оба", L"Ikkalasi"},
    {L"Phone", L"Телефон", L"Telefon"},
    {L"Waiting for phone…", L"Ожидание телефона…", L"Telefon kutilmoqda…"},
    {L"ACTIVITY", L"СОБЫТИЯ", L"FAOLLIK"},
    {L"Nothing yet.", L"Пока ничего.", L"Hozircha hech narsa yoʻq."},
    {L"Step {} of {}", L"Шаг {} из {}", L"{1} dan {0}-qadam"},
    {L"Next", L"Далее", L"Keyingi"},
    {L"Skip", L"Пропустить", L"Oʻtkazib yuborish"},
    {L"Finish", L"Готово", L"Tayyor"},
    {L"Open Bluetooth settings", L"Открыть настройки Bluetooth", L"Bluetooth sozlamalarini ochish"},
    {L"Welcome to MicPick", L"Добро пожаловать в MicPick", L"MicPick ga xush kelibsiz"},
    {L"Your phone becomes a wireless microphone for this PC over Bluetooth. Follow a few short steps.",
     L"Ваш телефон станет беспроводным микрофоном для этого ПК через Bluetooth. Выполните несколько коротких шагов.",
     L"Telefoningiz Bluetooth orqali shu kompyuter uchun simsiz mikrofonga aylanadi. Bir necha qisqa qadamni bajaring."},
    {L"Turn on Bluetooth", L"Включите Bluetooth", L"Bluetooth ni yoqing"},
    {L"MicPick needs Bluetooth. Click \"Open Bluetooth settings\" and turn it on. This step completes by itself.",
     L"MicPick нужен Bluetooth. Нажмите «Открыть настройки Bluetooth» и включите его. Шаг завершится сам.",
     L"MicPick ga Bluetooth kerak. «Bluetooth sozlamalarini ochish»ni bosing va uni yoqing. Bu qadam oʻzi yakunlanadi."},
    {L"Pair your phone", L"Сопрягите телефон", L"Telefonni juftlang"},
    {L"In Bluetooth settings click \"Add device\" → Bluetooth and choose your phone. Confirm the code on both devices, then click Next.",
     L"В настройках Bluetooth нажмите «Добавить устройство» → Bluetooth и выберите телефон. Подтвердите код на обоих устройствах и нажмите «Далее».",
     L"Bluetooth sozlamalarida «Qurilma qoʻshish» → Bluetooth ni bosing va telefoningizni tanlang. Ikkala qurilmada kodni tasdiqlang, keyin «Keyingi»ni bosing."},
    {L"Connect from the phone", L"Подключитесь с телефона", L"Telefondan ulaning"},
    {L"Open MicPick on the phone, choose this PC and tap Connect. This step completes when the phone connects.",
     L"Откройте MicPick на телефоне, выберите этот ПК и нажмите «Подключить». Шаг завершится после подключения.",
     L"Telefonda MicPick ni oching, shu kompyuterni tanlang va «Ulanish»ni bosing. Telefon ulanganda bu qadam yakunlanadi."},
    {L"Start the microphone", L"Включите микрофон", L"Mikrofonni yoqing"},
    {L"Click \"Start microphone\" (or tap the big button on the phone). Speak — the level meter moves.",
     L"Нажмите «Включить микрофон» (или большую кнопку на телефоне). Говорите — индикатор уровня двигается.",
     L"«Mikrofonni yoqish»ni bosing (yoki telefondagi katta tugmani). Gapiring — daraja koʻrsatkichi harakatlanadi."},
    {L"Use it in your apps", L"Используйте в приложениях", L"Ilovalarda ishlating"},
    {L"In Discord, Zoom, OBS or Windows sound settings choose \"MicPick Microphone\" as the input. The line under the title shows whether the virtual microphone driver is installed. Replay this tutorial with the ? button.",
     L"В Discord, Zoom, OBS или настройках звука Windows выберите вход «MicPick Microphone». Строка под заголовком показывает, установлен ли драйвер виртуального микрофона. Повторить обучение можно кнопкой «?».",
     L"Discord, Zoom, OBS yoki Windows ovoz sozlamalarida kirish sifatida «MicPick Microphone»ni tanlang. Sarlavha ostidagi qator virtual mikrofon drayveri oʻrnatilganini koʻrsatadi. Qoʻllanmani «?» tugmasi bilan qayta koʻrishingiz mumkin."},
};
static_assert(std::size(kTable) == size_t(Str::Count), "kTable must have one entry per Str");

int SystemLanguage() {
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
        case LANG_RUSSIAN: return 1;
        case LANG_UZBEK: return 2;
        default: return 0;
    }
}

int g_lang = SystemLanguage();  // 0 en, 1 ru, 2 uz

int Language() { return g_lang; }
}  // namespace

void SetLanguagePref(int pref) { g_lang = pref >= 1 && pref <= 3 ? pref - 1 : SystemLanguage(); }

const wchar_t* Tr(Str s) {
    const Entry& e = kTable[int(s)];
    switch (Language()) {
        case 1: return e.ru;
        case 2: return e.uz;
        default: return e.en;
    }
}

}  // namespace micpick::gui
