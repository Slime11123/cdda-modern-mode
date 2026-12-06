#pragma once
#ifndef CATA_SRC_FP3D_UI_LANGUAGE_H
#define CATA_SRC_FP3D_UI_LANGUAGE_H

#include "translation_manager.h"
#include "translations.h"

namespace fp3d_ui
{
// Modern Mode's bilingual literals also support embedded-NUL ImGui combo lists.
// Follow the active game locale (including Auto) and resolve on display, not at startup.
inline bool uses_chinese()
{
#if defined(LOCALIZE)
    static thread_local int version = -1;
    static thread_local bool chinese = false;
    const int current = detail::get_current_language_version();
    if( current != version ) {
        const std::string language = TranslationManager::GetInstance().GetCurrentLanguage();
        chinese = language == "zh" || language.rfind( "zh_", 0 ) == 0 ||
                  language.rfind( "zh-", 0 ) == 0;
        version = current;
    }
    return chinese;
#else
    return false;
#endif
}

inline const char *text( const char *english, const char *chinese )
{
    return uses_chinese() ? chinese : english;
}
}

#endif // CATA_SRC_FP3D_UI_LANGUAGE_H

