// pc stub: sys/system_properties.h
#pragma once
#define PROP_VALUE_MAX 92
#ifdef __cplusplus
extern "C" {
#endif
// Declaration only; actual impl provided in test file via macro override
int __system_property_get(const char* name, char* value);
#ifdef __cplusplus
}
#endif
