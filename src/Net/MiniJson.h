// Tiny helpers for the two Freesound JSON responses we need (no ArduinoJson dependency).
// Portable C++ so they are unit-tested on the PC.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

namespace gb {
namespace net {

// Find  "key" : <integer>  anywhere in |body|.
inline bool jsonInt(const char* body, const char* key, long& out){
	std::string pat = std::string("\"") + key + "\"";
	const char* p = strstr(body, pat.c_str());
	while(p){
		p += pat.size();
		while(*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
		if(*p == ':'){
			p++;
			while(*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
			if((*p >= '0' && *p <= '9') || *p == '-'){ out = strtol(p, nullptr, 10); return true; }
		}
		p = strstr(p, pat.c_str());
	}
	return false;
}

// Find  "key" : "string"  and copy it (JSON escapes decoded; non-ASCII \u escapes become '?').
inline bool jsonStr(const char* body, const char* key, char* out, size_t cap){
	if(cap == 0) return false;
	std::string pat = std::string("\"") + key + "\"";
	const char* p = strstr(body, pat.c_str());
	while(p){
		p += pat.size();
		while(*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
		if(*p == ':'){
			p++;
			while(*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
			if(*p == '"'){
				p++;
				size_t n = 0;
				while(*p && *p != '"'){
					char c = *p++;
					if(c == '\\' && *p){
						char e = *p++;
						switch(e){
							case 'n': case 't': case 'r': c = ' '; break;
							case 'u': {
								unsigned v = 0; int k = 0;
								for(; k < 4 && p[k]; k++){
									char h = p[k]; v <<= 4;
									if(h >= '0' && h <= '9') v |= (unsigned)(h - '0');
									else if(h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
									else if(h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
								}
								p += k;
								c = (v >= 32 && v < 127) ? (char) v : '?';
								break;
							}
							default: c = e; break;      // \" \\ \/
						}
					}
					if(n + 1 < cap) out[n++] = c;
				}
				out[n] = 0;
				return true;
			}
		}
		p = strstr(p, pat.c_str());
	}
	return false;
}

inline std::string urlEncode(const char* s){
	static const char* hex = "0123456789ABCDEF";
	std::string o;
	for(; *s; s++){
		unsigned char c = (unsigned char) *s;
		if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~'){
			o += (char) c;
		}else{
			o += '%'; o += hex[c >> 4]; o += hex[c & 15];
		}
	}
	return o;
}

// Freesound search filter for short, CC0-licensed sounds (optionally restricted to a tag).
inline std::string buildFilter(const char* tag, float maxSeconds){
	char dur[48];
	snprintf(dur, sizeof dur, "duration:[0.05 TO %.2f]", (double) maxSeconds);
	std::string f = dur;
	f += " license:\"Creative Commons 0\"";
	if(tag && *tag){ f += " tag:"; f += tag; }
	return f;
}

inline bool endsWith(const std::string& s, const char* suffix){
	size_t n = strlen(suffix);
	return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

// Host name of an http(s) URL ("https://cdn.freesound.org/x" -> "cdn.freesound.org")
inline std::string urlHost(const std::string& url){
	size_t a = url.find("://");
	a = (a == std::string::npos) ? 0 : a + 3;
	size_t b = url.find_first_of("/:?", a);
	return url.substr(a, b == std::string::npos ? std::string::npos : b - a);
}

// ---- search result list ------------------------------------------------------------------------------
struct Candidate {
	long id;
	char name[48];
	char user[32];
	char license[40];
	char url[160];
};

// Next top-level {...} object starting at *p (strings and nesting are respected). Moves *p behind it.
inline bool nextJsonObject(const char*& p, const char*& begin, const char*& end){
	while(*p && *p != '{' && *p != ']') p++;
	if(*p != '{') return false;
	begin = p;
	int depth = 0;
	bool inStr = false;
	for(; *p; p++){
		char c = *p;
		if(inStr){
			if(c == '\\' && p[1]) p++;
			else if(c == '"') inStr = false;
		}else if(c == '"') inStr = true;
		else if(c == '{') depth++;
		else if(c == '}'){ if(--depth == 0){ p++; end = p; return true; } }
	}
	return false;
}

// Parses  {"count":..,"results":[{..},{..}]}  into |out| (max |maxN| entries). Entries without a preview URL are skipped.
inline int parseCandidates(const char* body, Candidate* out, int maxN, const char* previewKey){
	const char* p = strstr(body, "\"results\"");
	if(!p) return 0;
	p = strchr(p, '[');
	if(!p) return 0;
	p++;
	int n = 0;
	const char *b, *e;
	while(n < maxN && nextJsonObject(p, b, e)){
		std::string obj(b, (size_t)(e - b));
		Candidate c; memset(&c, 0, sizeof c);
		if(!jsonStr(obj.c_str(), previewKey, c.url, sizeof c.url)) continue;
		long id = 0; jsonInt(obj.c_str(), "id", id); c.id = id;
		jsonStr(obj.c_str(), "name", c.name, sizeof c.name);
		jsonStr(obj.c_str(), "username", c.user, sizeof c.user);
		jsonStr(obj.c_str(), "license", c.license, sizeof c.license);
		out[n++] = c;
	}
	return n;
}

} // namespace net
} // namespace gb
