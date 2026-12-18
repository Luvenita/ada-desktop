#include "pch.h"
#include "config/i18n.h"
#include "config/settings.h"

namespace ada {
namespace {
#define X(id, en, tr) L"" en,
const wchar_t* kEn[] = {ADA_STRINGS(X)};
#undef X
#define X(id, en, tr) L"" tr,
const wchar_t* kTr[] = {ADA_STRINGS(X)};
#undef X
static_assert(std::size(kEn) == (size_t)S::Count);
static_assert(std::size(kTr) == (size_t)S::Count);
} // namespace

const wchar_t* T(S id) {
    size_t i = (size_t)id;
    if (i >= (size_t)S::Count) return L"";
    return lang_tr() ? kTr[i] : kEn[i];
}

} // namespace ada
