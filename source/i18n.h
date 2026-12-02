#ifndef I18N_H
#define I18N_H

/*
 * Compile-time UI localization.
 *
 * The default build uses Russian.  Builds with -DUI_ENGLISH or
 * -DUI_UKRAINIAN use the corresponding literal.  Keeping all translations
 * next to the call site makes missing translations obvious.
 */
#if defined(UI_UKRAINIAN)
#define S(ru, en, uk) uk
#elif defined(UI_ENGLISH)
#define S(ru, en, uk) en
#else
#define S(ru, en, uk) ru
#endif

#endif
