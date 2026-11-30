/* The four texts of the loading screen of the launch-time shader compile (toolkit patch #87,
 * RSX_PREWARM_LABELS = "compiling|pipelines|reading the cache|reading the game's shaders"), in every
 * language the title has. This file is UTF-8 (the backend reads the variable as UTF-8).
 * port_prewarm_labels() answers for the language the title will be told: PS3_LANG when set (a code
 * or a CELL_SYSUTIL_LANG_* number, as libs/system/cellSysutil.c reads it), else the host's UI
 * language; nullptr = English, the backend's own texts. */
#pragma once
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif

static inline const char* port_prewarm_labels()
{
    static const struct { const char* code; int id; unsigned win; const char* text; } k[] = {
        { "fr", 2, 0x0C, "Compilation des shaders|Création des pipelines|Lecture du cache de shaders|Lecture des shaders du jeu" },
        { "es", 3, 0x0A, "Compilando shaders|Creando pipelines|Leyendo la caché de shaders|Leyendo los shaders del juego" },
        { "de", 4, 0x07, "Shader werden kompiliert|Pipelines werden erstellt|Shader-Cache wird gelesen|Shader des Spiels werden gelesen" },
        { "it", 5, 0x10, "Compilazione degli shader|Creazione delle pipeline|Lettura della cache degli shader|Lettura degli shader del gioco" },
        { "nl", 6, 0x13, "Shaders compileren|Pipelines aanmaken|Shadercache lezen|Shaders van het spel lezen" },
        { "pt", 7, 0x16, "A compilar shaders|A criar pipelines|A ler a cache de shaders|A ler os shaders do jogo" },
        { "ru", 8, 0x19, "Компиляция шейдеров|Создание конвейеров|Чтение кэша шейдеров|Чтение шейдеров игры" },
        { "ko", 9, 0x12, "셰이더 컴파일 중|파이프라인 생성 중|셰이더 캐시 읽는 중|게임 셰이더 읽는 중" },
        { "fi", 12, 0x0B, "Käännetään varjostimia|Luodaan liukuhihnoja|Luetaan varjostinvälimuistia|Luetaan pelin varjostimia" },
        { "sv", 13, 0x1D, "Kompilerar shaders|Skapar pipelines|Läser shadercachen|Läser spelets shaders" },
        { "da", 14, 0x06, "Kompilerer shadere|Opretter pipelines|Læser shader-cachen|Læser spillets shadere" },
        { "no", 15, 0x14, "Kompilerer shadere|Oppretter pipelines|Leser shader-hurtigbufferen|Leser spillets shadere" },
        { "pl", 16, 0x15, "Kompilowanie shaderów|Tworzenie potoków|Odczyt pamięci podręcznej shaderów|Odczyt shaderów gry" },
        { "pt-br", 17, 0, "Compilando shaders|Criando pipelines|Lendo o cache de shaders|Lendo os shaders do jogo" },
    };
    const char* e = getenv("PS3_LANG");
    if (e && *e) {
        char* end = nullptr;
        const long n = strtol(e, &end, 10);
        const bool num = end && *end == 0;
        for (const auto& l : k)
            if (num ? l.id == (int)n : _stricmp(e, l.code) == 0) return l.text;
        return nullptr;                     /* English, Japanese, Chinese, Turkish... : the English texts */
    }
#ifdef _WIN32
    const LANGID id = GetUserDefaultUILanguage();
    const unsigned prim = id & 0x3FFu, sub = (unsigned)id >> 10;
    if (prim == 0x16 && sub == 0x01) return k[13].text;          /* Portuguese (Brazil) */
    for (const auto& l : k)
        if (l.win && l.win == prim) return l.text;
#endif
    return nullptr;
}
