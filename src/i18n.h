// Two languages, written next to each other where they are used.
#pragma once
#include <QString>

inline bool gPolish = true;

inline QString
T(const char* pl, const char* en)
{
	return QString::fromUtf8(gPolish ? pl : en);
}
