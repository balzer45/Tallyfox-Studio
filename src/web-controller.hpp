/*
 * Tallyfox Studio - the built-in web controller's pages (the .html files in src/web, compiled in by
 * CMakeLists.txt): http://<host>:8088/ and /tally.html?input=<n>
 */
#pragma once
#include <cstddef>
#include <string>

extern const unsigned char kWebPage_controller[];
extern const size_t kWebPage_controller_size;
extern const unsigned char kWebPage_tally[];
extern const size_t kWebPage_tally_size;

inline const std::string &webControllerHtml()
{
	static const std::string html(reinterpret_cast<const char *>(kWebPage_controller), kWebPage_controller_size);
	return html;
}

inline const std::string &webTallyHtml()
{
	static const std::string html(reinterpret_cast<const char *>(kWebPage_tally), kWebPage_tally_size);
	return html;
}
