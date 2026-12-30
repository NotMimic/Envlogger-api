// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/locales.h"

#include <algorithm>

namespace rbx::dt {
namespace {

const char* latin(int hour, int, bool lower) {
    return hour < 12 ? (lower ? "am" : "AM") : (lower ? "pm" : "PM");
}
const char* japanese(int hour, int, bool) { return hour < 12 ? "午前" : "午後"; }
const char* korean(int hour, int, bool) { return hour < 12 ? "오전" : "오후"; }
const char* russian(int hour, int, bool) {
    return hour < 4 ? "ночи" : hour < 12 ? "утра" : hour < 17 ? "дня" : "вечера";
}
const char* chinese(int hour, int minute, bool) {
    const int at = hour * 100 + minute;
    return at < 600 ? "凌晨" : at < 900 ? "早上" : at < 1130 ? "上午" : at < 1230 ? "中午" : at < 1800 ? "下午" : "晚上";
}
const char* mexican(int hour, int, bool) { return hour < 12 ? "a.m." : "p.m."; }
const char* dutch(int hour, int, bool lower) {
    return hour < 12 ? (lower ? "a.m." : "A.M.") : (lower ? "p.m." : "P.M.");
}
const char* arabic(int hour, int, bool) { return hour < 12 ? "ص" : "م"; }

const Names kEnglish = {{"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November",
        "December"},
    {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"},
    {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"},
    {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"},
    {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"}};
const Names kFrench = {{"janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre",
        "décembre"},
    {"janv.", "févr.", "mars", "avr.", "mai", "juin", "juil.", "août", "sept.", "oct.", "nov.", "déc."},
    {"dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"},
    {"dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam."},
    {"di", "lu", "ma", "me", "je", "ve", "sa"}};
const Names kGerman = {{"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober", "November",
        "Dezember"},
    {"Jan.", "Feb.", "März", "Apr.", "Mai", "Juni", "Juli", "Aug.", "Sep.", "Okt.", "Nov.", "Dez."},
    {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"},
    {"So.", "Mo.", "Di.", "Mi.", "Do.", "Fr.", "Sa."},
    {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"}};
const Names kSpanish = {{"enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre", "noviembre",
        "diciembre"},
    {"ene.", "feb.", "mar.", "abr.", "may.", "jun.", "jul.", "ago.", "sep.", "oct.", "nov.", "dic."},
    {"domingo", "lunes", "martes", "miércoles", "jueves", "viernes", "sábado"},
    {"dom.", "lun.", "mar.", "mié.", "jue.", "vie.", "sáb."},
    {"do", "lu", "ma", "mi", "ju", "vi", "sá"}};
const Names kItalian = {{"gennaio", "febbraio", "marzo", "aprile", "maggio", "giugno", "luglio", "agosto", "settembre", "ottobre",
        "novembre", "dicembre"},
    {"gen", "feb", "mar", "apr", "mag", "giu", "lug", "ago", "set", "ott", "nov", "dic"},
    {"domenica", "lunedì", "martedì", "mercoledì", "giovedì", "venerdì", "sabato"},
    {"dom", "lun", "mar", "mer", "gio", "ven", "sab"},
    {"do", "lu", "ma", "me", "gi", "ve", "sa"}};
const Names kPortuguese = {{"Janeiro", "Fevereiro", "Março", "Abril", "Maio", "Junho", "Julho", "Agosto", "Setembro", "Outubro",
        "Novembro", "Dezembro"},
    {"Jan", "Fev", "Mar", "Abr", "Mai", "Jun", "Jul", "Ago", "Set", "Out", "Nov", "Dez"},
    {"Domingo", "Segunda-feira", "Terça-feira", "Quarta-feira", "Quinta-feira", "Sexta-feira", "Sábado"},
    {"Dom", "Seg", "Ter", "Qua", "Qui", "Sex", "Sáb"},
    {"Do", "2ª", "3ª", "4ª", "5ª", "6ª", "Sá"}};
const Names kRussian = {{"январь", "февраль", "март", "апрель", "май", "июнь", "июль", "август", "сентябрь", "октябрь", "ноябрь",
        "декабрь"},
    {"янв.", "февр.", "март", "апр.", "май", "июнь", "июль", "авг.", "сент.", "окт.", "нояб.", "дек."},
    {"воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота"},
    {"вс", "пн", "вт", "ср", "чт", "пт", "сб"},
    {"вс", "пн", "вт", "ср", "чт", "пт", "сб"}};
const Names kJapanese = {{"一月", "二月", "三月", "四月", "五月", "六月", "七月", "八月", "九月", "十月", "十一月", "十二月"},
    {"1月", "2月", "3月", "4月", "5月", "6月", "7月", "8月", "9月", "10月", "11月", "12月"},
    {"日曜日", "月曜日", "火曜日", "水曜日", "木曜日", "金曜日", "土曜日"},
    {"日", "月", "火", "水", "木", "金", "土"},
    {"日", "月", "火", "水", "木", "金", "土"}};
const Names kKorean = {{"1월", "2월", "3월", "4월", "5월", "6월", "7월", "8월", "9월", "10월", "11월", "12월"},
    {"1월", "2월", "3월", "4월", "5월", "6월", "7월", "8월", "9월", "10월", "11월", "12월"},
    {"일요일", "월요일", "화요일", "수요일", "목요일", "금요일", "토요일"},
    {"일", "월", "화", "수", "목", "금", "토"},
    {"일", "월", "화", "수", "목", "금", "토"}};
const Names kChinese = {{"一月", "二月", "三月", "四月", "五月", "六月", "七月", "八月", "九月", "十月", "十一月", "十二月"},
    {"1月", "2月", "3月", "4月", "5月", "6月", "7月", "8月", "9月", "10月", "11月", "12月"},
    {"星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"},
    {"周日", "周一", "周二", "周三", "周四", "周五", "周六"},
    {"日", "一", "二", "三", "四", "五", "六"}};
const Names kTraditional = {{"一月", "二月", "三月", "四月", "五月", "六月", "七月", "八月", "九月", "十月", "十一月", "十二月"},
    {"1月", "2月", "3月", "4月", "5月", "6月", "7月", "8月", "9月", "10月", "11月", "12月"},
    {"星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"},
    {"週日", "週一", "週二", "週三", "週四", "週五", "週六"},
    {"日", "一", "二", "三", "四", "五", "六"}};
const Names kDutch = {{"januari", "februari", "maart", "april", "mei", "juni", "juli", "augustus", "september", "oktober", "november",
        "december"},
    {"jan.", "feb.", "mrt.", "apr.", "mei", "jun.", "jul.", "aug.", "sep.", "okt.", "nov.", "dec."},
    {"zondag", "maandag", "dinsdag", "woensdag", "donderdag", "vrijdag", "zaterdag"},
    {"zo.", "ma.", "di.", "wo.", "do.", "vr.", "za."},
    {"zo", "ma", "di", "wo", "do", "vr", "za"}};
const Names kArabic = {{"يناير", "فبراير", "مارس", "أبريل", "مايو", "يونيو", "يوليو", "أغسطس", "سبتمبر", "أكتوبر", "نوفمبر",
        "ديسمبر"},
    {"يناير", "فبراير", "مارس", "أبريل", "مايو", "يونيو", "يوليو", "أغسطس", "سبتمبر", "أكتوبر", "نوفمبر",
        "ديسمبر"},
    {"الأحد", "الإثنين", "الثلاثاء", "الأربعاء", "الخميس", "الجمعة", "السبت"},
    {"أحد", "إثنين", "ثلاثاء", "أربعاء", "خميس", "جمعة", "سبت"},
    {"أحد", "إثنين", "ثلاثاء", "أربعاء", "خميس", "جمعة", "سبت"}};

// LeakD Env Logger
const Locale kLocales[] = {
    {"en-us", &kEnglish,
        {"h:mm A", "h:mm:ss A", "MM/DD/YYYY", "MMMM D, YYYY", "MMMM D, YYYY h:mm A", "dddd, MMMM D, YYYY h:mm A",
            "M/D/YYYY", "MMM D, YYYY", "MMM D, YYYY h:mm A", "ddd, MMM D, YYYY h:mm A"},
        latin},
    {"en-gb", &kEnglish,
        {"HH:mm", "HH:mm:ss", "DD/MM/YYYY", "D MMMM YYYY", "D MMMM YYYY HH:mm", "dddd, D MMMM YYYY HH:mm", "D/M/YYYY",
            "D MMM YYYY", "D MMM YYYY HH:mm", "ddd, D MMM YYYY HH:mm"},
        latin},
    {"fr-fr", &kFrench,
        {"HH:mm", "HH:mm:ss", "DD/MM/YYYY", "D MMMM YYYY", "D MMMM YYYY HH:mm", "dddd D MMMM YYYY HH:mm", "D/M/YYYY",
            "D MMM YYYY", "D MMM YYYY HH:mm", "ddd D MMM YYYY HH:mm"},
        latin},
    {"de-de", &kGerman,
        {"HH:mm", "HH:mm:ss", "DD.MM.YYYY", "D. MMMM YYYY", "D. MMMM YYYY HH:mm", "dddd, D. MMMM YYYY HH:mm",
            "D.M.YYYY", "D. MMM YYYY", "D. MMM YYYY HH:mm", "ddd, D. MMM YYYY HH:mm"},
        latin},
    {"es-es", &kSpanish,
        {"H:mm", "H:mm:ss", "DD/MM/YYYY", "D [de] MMMM [de] YYYY", "D [de] MMMM [de] YYYY H:mm",
            "dddd, D [de] MMMM [de] YYYY H:mm", "D/M/YYYY", "D [de] MMM [de] YYYY", "D [de] MMM [de] YYYY H:mm",
            "ddd, D [de] MMM [de] YYYY H:mm"},
        latin},
    {"it-it", &kItalian,
        {"HH:mm", "HH:mm:ss", "DD/MM/YYYY", "D MMMM YYYY", "D MMMM YYYY HH:mm", "dddd D MMMM YYYY HH:mm", "D/M/YYYY",
            "D MMM YYYY", "D MMM YYYY HH:mm", "ddd D MMM YYYY HH:mm"},
        latin},
    {"pt-br", &kPortuguese,
        {"HH:mm", "HH:mm:ss", "DD/MM/YYYY", "D [de] MMMM [de] YYYY", "D [de] MMMM [de] YYYY [às] HH:mm",
            "dddd, D [de] MMMM [de] YYYY [às] HH:mm", "D/M/YYYY", "D [de] MMM [de] YYYY",
            "D [de] MMM [de] YYYY [às] HH:mm", "ddd, D [de] MMM [de] YYYY [às] HH:mm"},
        latin},
    {"ru-ru", &kRussian,
        {"H:mm", "H:mm:ss", "DD.MM.YYYY", "D MMMM YYYY г.", "D MMMM YYYY г., H:mm", "dddd, D MMMM YYYY г., H:mm",
            "D.M.YYYY", "D MMM YYYY г.", "D MMM YYYY г., H:mm", "ddd, D MMM YYYY г., H:mm"},
        russian},
    {"ja-jp", &kJapanese,
        {"HH:mm", "HH:mm:ss", "YYYY/MM/DD", "YYYY年M月D日", "YYYY年M月D日 HH:mm", "YYYY年M月D日 dddd HH:mm",
            "YYYY/MM/DD", "YYYY年M月D日", "YYYY年M月D日 HH:mm", "YYYY年M月D日(ddd) HH:mm"},
        japanese},
    {"ko-kr", &kKorean,
        {"A h:mm", "A h:mm:ss", "YYYY.MM.DD.", "YYYY년 MMMM D일", "YYYY년 MMMM D일 A h:mm",
            "YYYY년 MMMM D일 dddd A h:mm", "YYYY.MM.DD.", "YYYY년 MMMM D일", "YYYY년 MMMM D일 A h:mm",
            "YYYY년 MMMM D일 dddd A h:mm"},
        korean},
    {"zh-cn", &kChinese,
        {"HH:mm", "HH:mm:ss", "YYYY/MM/DD", "YYYY年M月D日", "YYYY年M月D日Ah点mm分", "YYYY年M月D日ddddAh点mm分",
            "YYYY/M/D", "YYYY年M月D日", "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm"},
        chinese},
    {"en-au", &kEnglish,
        {"h:mm A", "h:mm:ss A", "DD/MM/YYYY", "D MMMM YYYY",
            "D MMMM YYYY h:mm A", "dddd, D MMMM YYYY h:mm A", "D/M/YYYY",
            "D MMM YYYY", "D MMM YYYY h:mm A", "ddd, D MMM YYYY h:mm A"},
        latin},
    {"en-nz", &kEnglish,
        {"h:mm A", "h:mm:ss A", "DD/MM/YYYY", "D MMMM YYYY",
            "D MMMM YYYY h:mm A", "dddd, D MMMM YYYY h:mm A", "D/M/YYYY",
            "D MMM YYYY", "D MMM YYYY h:mm A", "ddd, D MMM YYYY h:mm A"},
        latin},
    {"en-ca", &kEnglish,
        {"h:mm A", "h:mm:ss A", "YYYY-MM-DD", "MMMM D, YYYY",
            "MMMM D, YYYY h:mm A", "dddd, MMMM D, YYYY h:mm A", "YYYY-M-D",
            "MMM D, YYYY", "MMM D, YYYY h:mm A", "ddd, MMM D, YYYY h:mm A"},
        latin},
    {"fr-ca", &kFrench,
        {"HH:mm", "HH:mm:ss", "YYYY-MM-DD", "D MMMM YYYY",
            "D MMMM YYYY HH:mm", "dddd D MMMM YYYY HH:mm", "YYYY-M-D",
            "D MMM YYYY", "D MMM YYYY HH:mm", "ddd D MMM YYYY HH:mm"},
        latin},
    {"es-mx", &kSpanish,
        {"h:mm A", "h:mm:ss A", "DD/MM/YYYY", "D [de] MMMM [de] YYYY",
            "D [de] MMMM [de] YYYY h:mm A", "dddd, D [de] MMMM [de] YYYY h:mm A", "D/M/YYYY",
            "D [de] MMM [de] YYYY", "D [de] MMM [de] YYYY h:mm A", "ddd, D [de] MMM [de] YYYY h:mm A"},
        mexican},
    {"pt-pt", &kPortuguese,
        {"HH:mm", "HH:mm:ss", "DD/MM/YYYY", "D [de] MMMM [de] YYYY",
            "D [de] MMMM [de] YYYY HH:mm", "dddd, D [de] MMMM [de] YYYY HH:mm", "D/M/YYYY",
            "D [de] MMM [de] YYYY", "D [de] MMM [de] YYYY HH:mm", "ddd, D [de] MMM [de] YYYY HH:mm"},
        latin},
    {"zh-tw", &kTraditional,
        {"HH:mm", "HH:mm:ss", "YYYY/MM/DD", "YYYY年M月D日",
            "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm", "YYYY/M/D",
            "YYYY年M月D日", "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm"},
        chinese},
    {"zh-hk", &kTraditional,
        {"HH:mm", "HH:mm:ss", "YYYY/MM/DD", "YYYY年M月D日",
            "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm", "YYYY/M/D",
            "YYYY年M月D日", "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm"},
        chinese},
    {"zh-hant", &kTraditional,
        {"HH:mm", "HH:mm:ss", "YYYY/MM/DD", "YYYY年M月D日",
            "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm", "YYYY/M/D",
            "YYYY年M月D日", "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm"},
        chinese},
    {"zh-hans", &kChinese,
        {"HH:mm", "HH:mm:ss", "YYYY/MM/DD", "YYYY年M月D日", "YYYY年M月D日Ah点mm分", "YYYY年M月D日ddddAh点mm分",
            "YYYY/M/D", "YYYY年M月D日", "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm"},
        chinese},
    {"zh-cjv", &kChinese,
        {"HH:mm", "HH:mm:ss", "YYYY/MM/DD", "YYYY年M月D日", "YYYY年M月D日Ah点mm分", "YYYY年M月D日ddddAh点mm分",
            "YYYY/M/D", "YYYY年M月D日", "YYYY年M月D日 HH:mm", "YYYY年M月D日dddd HH:mm"},
        chinese},
    {"nl-nl", &kDutch,
        {"HH:mm", "HH:mm:ss", "DD-MM-YYYY", "D MMMM YYYY",
            "D MMMM YYYY HH:mm", "dddd D MMMM YYYY HH:mm", "D-M-YYYY",
            "D MMM YYYY", "D MMM YYYY HH:mm", "ddd D MMM YYYY HH:mm"},
        dutch},
    {"ar-001", &kArabic,
        {"HH:mm", "HH:mm:ss", "D/\u200FM/\u200FYYYY", "D MMMM YYYY",
            "D MMMM YYYY HH:mm", "dddd D MMMM YYYY HH:mm", "D/\u200FM/\u200FYYYY",
            "D MMM YYYY", "D MMM YYYY HH:mm", "ddd D MMM YYYY HH:mm"},
        arabic},
};

// by LeakD
char plain(char c) { return c == '_' ? '-' : c >= 'A' && c <= 'Z' ? char(c + 32) : c; }

}

const Locale& localeOf(std::string_view id) {
    for (const Locale& locale : kLocales)
        if (std::equal(id.begin(), id.end(), locale.id.begin(), locale.id.end(), [](char a, char b) { return plain(a) == b; }))
            return locale;
    return kLocales[0];
}

}
