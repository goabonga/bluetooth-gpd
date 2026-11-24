/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */
#include "toml_bridge.h"
#include <cstdio>
#include <json-c/json.h>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <toml.hpp>

namespace
{
struct json_deleter {
	void operator()(json_object *object) const
	{
		if (object)
			json_object_put(object);
	}
};
using json_ptr = std::unique_ptr<json_object, json_deleter>;
json_ptr checked(json_object *object)
{
	if (!object)
		throw std::bad_alloc();
	return json_ptr(object);
}
json_ptr convert(const toml::value &value, unsigned depth)
{
	if (depth > 64)
		throw std::runtime_error(
		    "TOML configuration is nested too deeply");
	if (value.is_table()) {
		auto object = checked(json_object_new_object());
		for (const auto &entry : value.as_table()) {
			if (entry.first.find('\0') != std::string::npos)
				throw std::runtime_error(
				    "NUL in TOML table key");
			auto child = convert(entry.second, depth + 1);
			if (json_object_object_add(object.get(),
						   entry.first.c_str(),
						   child.get()) < 0)
				throw std::bad_alloc();
			auto *transferred = child.release();
			(void)transferred;
		}
		return object;
	}
	if (value.is_array()) {
		auto array = checked(json_object_new_array());
		for (const auto &entry : value.as_array()) {
			auto child = convert(entry, depth + 1);
			if (json_object_array_add(array.get(), child.get()) < 0)
				throw std::bad_alloc();
			auto *transferred = child.release();
			(void)transferred;
		}
		return array;
	}
	if (value.is_string()) {
		const auto &text = value.as_string();
		return checked(json_object_new_string_len(
		    text.data(), static_cast<int>(text.size())));
	}
	if (value.is_integer())
		return checked(json_object_new_int64(value.as_integer()));
	if (value.is_boolean())
		return checked(json_object_new_boolean(value.as_boolean()));
	if (value.is_floating())
		return checked(json_object_new_double(value.as_floating()));
	throw std::runtime_error(
	    "Date/time values are not supported in bluetooth settings");
}
} // namespace
extern "C" json_object *bgpd_toml_parse(const char *text, size_t length,
					const char *path, char *error,
					size_t cap)
{
	try {
		std::istringstream input(std::string(text, length));
		auto document = toml::parse(input, path);
		return convert(document, 0).release();
	} catch (const std::exception &exception) {
		std::snprintf(error, cap, "%s", exception.what());
	} catch (...) {
		std::snprintf(error, cap, "Cannot parse TOML configuration");
	}
	return nullptr;
}
