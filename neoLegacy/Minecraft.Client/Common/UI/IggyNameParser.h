#pragma once

inline bool IggyNameEquals(const IggyUTF16 *name, const IggyUTF16 *expected)
{
	if (!name || !expected)
		return false;
	while (*name && *expected && *name == *expected)
	{
		++name;
		++expected;
	}
	return *name == 0 && *expected == 0;
}

inline bool ParseIggyNameInteger(const IggyUTF16 *name, const IggyUTF16 *prefix, int &value)
{
	if (!name || !prefix)
		return false;

	while (*prefix && *name == *prefix)
	{
		++name;
		++prefix;
	}
	if (*prefix || *name < '0' || *name > '9')
		return false;

	int parsedValue = 0;
	while (*name >= '0' && *name <= '9')
	{
		parsedValue = parsedValue * 10 + (*name - '0');
		++name;
	}
	if (*name)
		return false;

	value = parsedValue;
	return true;
}
