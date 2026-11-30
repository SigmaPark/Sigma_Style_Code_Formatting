/*  SPDX-FileCopyrightText: (c) 2020 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include "lexer.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <utility>

namespace sak{
	enum class Mode{ normal, line_comment, block_comment, string_lit, char_lit, raw_string };

	struct Scan_state;
	struct Line_result;

	static auto is_digit_sep(std::string const &line, int const i)->bool;
	static auto Word_start(std::string const &line, int const quote)->int;
	static auto is_raw_prefix(std::string const &line, int const quote)->bool;
	static auto raw_closes_at(std::string const &line, int const i, std::string const &delim)->bool;
	static auto is_preproc_line(std::string const &line)->bool;
	static auto Kind_of(Mode const m)->Seg_kind;

	static auto Scan_one_line(
		std::string const &line, int const row, Scan_state const &in
	)->Line_result;

	static auto Kind_name(Seg_kind const k)->std::string;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// 행 사이로 넘기는 스캔 상태. raw_string 은 구분자를, preproc 은 '\' 줄연장을 이어간다.
struct sak::Scan_state{
	Mode mode;
	std::string raw_delim;
	bool preproc_cont;
};

struct sak::Line_result{
	std::vector<Segment> segs;
	Scan_state out_state;
};
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// '가 문자 리터럴 시작이 아니라 숫자 구분자(1'000, 0xa'b)인지 어림한다.
auto sak::is_digit_sep(std::string const &line, int const i)->bool{
	if(
		i == 0 || i + 1 >= static_cast<int>(line.size())
		|| !std::isxdigit( static_cast<unsigned char>(line[i - 1]) )
		|| !std::isxdigit( static_cast<unsigned char>(line[i + 1]) )
	){
		return false;
	}

	auto const  
		head
		= std::find_if_not(
			line.crend() - i, line.crend(),
			[](char const c)->bool{
				return
					std::isalnum( static_cast<unsigned char>(c) )
					|| c == '_' || c == '.' || c == '\''
				;
			}
		).base()
	;

	return
		std::isdigit( static_cast<unsigned char>(head[0]) )
		|| (  head[0] == '.' && std::isdigit( static_cast<unsigned char>(head[1]) )  )
	;
}

// '"'(위치 quote) 앞의 식별자 런 시작 위치.
auto sak::Word_start(std::string const &line, int const quote)->int{
	return
		static_cast<int>(
			std::find_if_not(
				line.crend() - quote, line.crend(),
				[](char const c)->bool{
					return std::isalnum( static_cast<unsigned char>(c) ) || c == '_';
				}
			).base()
			- line.cbegin()
		)
	;
}

// '"'(위치 quote) 가 raw 문자열 접두사(R/LR/uR/UR/u8R) 뒤인지 판정한다.
auto sak::is_raw_prefix(std::string const &line, int const quote)->bool{
	int const start = Word_start(line, quote);
	std::string const pfx = line.substr(start, quote - start);

	return pfx == "R" || pfx == "LR" || pfx == "uR" || pfx == "UR" || pfx == "u8R";
}

// 위치 i 의 ')' 에서 raw 문자열이 )delim" 로 닫히는지.
auto sak::raw_closes_at(std::string const &line, int const i, std::string const &delim)->bool{
	int const dlen = static_cast<int>(delim.size()), quote = i + 1 + dlen;

	return
		line[i] == ')' && quote < static_cast<int>(line.size())
		&& line.compare(i + 1, dlen, delim) == 0 && line[quote] == '"'
	;
}

// 행의 첫 비공백 문자가 '#' 인지(전처리 지시행).
auto sak::is_preproc_line(std::string const &line)->bool{
	std::size_t const p = line.find_first_not_of(" \t");

	return p != std::string::npos && line[p] == '#';
}

auto sak::Kind_of(Mode const m)->Seg_kind{
	switch(m){
	case Mode::line_comment:
	case Mode::block_comment:
		return Seg_kind::comment;

	case Mode::string_lit:
		return Seg_kind::string_lit;

	case Mode::char_lit:
		return Seg_kind::char_lit;

	case Mode::raw_string:
		return Seg_kind::raw_string;

	default:
		return Seg_kind::code;
	}
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// 한 행을 in 상태로 시작해 좌->우로 스캔, 세그먼트와 다음 행으로 넘길 상태를 낸다.
auto sak::Scan_one_line(
	std::string const &line, int const row, Scan_state const &in
)->Line_result{
	int const n = static_cast<int>(line.size());

	// 직전 preproc 행이 '\'로 이어졌으면 이 행 전체가 preproc.
	// normal 에서 시작하는 행이 '#' 지시행이면 통째로 preproc.
	if(  in.preproc_cont || ( in.mode == Mode::normal && is_preproc_line(line) )  ){
		return
			{
				std::vector<Segment>(n > 0 ? 1 : 0, Segment{ Seg_kind::preproc, row, 0, n }),
				Scan_state{ Mode::normal, "", n > 0 && line[n - 1] == '\\' }
			}
		;
	}

	std::vector<Segment> segs;
	Mode mode = in.mode;
	std::string raw_delim = in.raw_delim;
	int seg_start = 0;

	auto const  
		turn_f
		= [&segs, &mode, &seg_start, row](int const at, Mode const next){
			if(at > seg_start){
				segs.push_back( Segment{ Kind_of(mode), row, seg_start, at - seg_start } );
			}

			seg_start = at;
			mode = next;
		}
	;

	for(int i = 0; i < n;){
		char const c = line[i];
		bool const has_next = i + 1 < n;

		if(mode == Mode::normal){
			if(c == '/' && has_next && line[i + 1] == '/'){
				turn_f(i, Mode::line_comment);
				i = n;
			}
			else if(c == '/' && has_next && line[i + 1] == '*'){
				turn_f(i, Mode::block_comment);
				i += 2;
			}
			else if( c == '"' && is_raw_prefix(line, i) ){
				turn_f( Word_start(line, i), Mode::raw_string );

				// 구분자: '"' 다음부터 '(' 전까지.
				int const  
					paren
					= static_cast<int>(
						std::find(line.cbegin() + i + 1, line.cend(), '(') - line.cbegin()
					)
				;

				raw_delim = line.substr(i + 1, paren - i - 1);
				i = paren < n ? paren + 1 : n;
			}
			else if(c == '"'){
				turn_f(i++, Mode::string_lit);
			}
			else if( c == '\'' && !is_digit_sep(line, i) ){
				turn_f(i++, Mode::char_lit);
			}
			else{
				++i;
			}
		}
		else if(mode == Mode::block_comment){
			if(c == '*' && has_next && line[i + 1] == '/'){
				turn_f(i += 2, Mode::normal);
			}
			else{
				++i;
			}
		}
		else if(mode == Mode::raw_string){
			if( raw_closes_at(line, i, raw_delim) ){
				turn_f( i += static_cast<int>(raw_delim.size()) + 2, Mode::normal );
			}
			else{
				++i;
			}
		}
		else if(c == '\\' && has_next){
			i += 2;
		}
		else if( c == (mode == Mode::string_lit ? '"' : '\'') ){
			turn_f(++i, Mode::normal);
		}
		else{
			++i;
		}
	}

	turn_f(n, mode);

	bool const raw = mode == Mode::raw_string;

	return
		{
			std::move(segs),
			Scan_state{
				raw || mode == Mode::block_comment ? mode : Mode::normal,
				raw ? std::move(raw_delim) : std::string{},
				false
			}
		}
	;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

auto sak::scan_lines(Lines const &lines)->Seg_lines{
	Seg_lines result;
	result.reserve(lines.size());

	Scan_state carry{ Mode::normal, "", false };

	for(std::string const &line : lines){
		Line_result r = Scan_one_line( line, static_cast<int>(result.size()), carry );

		result.emplace_back( std::move(r.segs) );
		carry = std::move(r.out_state);
	}

	return result;
}

// 무효 세그먼트를 같은 길이의 '@' 로 덮고, code 는 원문 그대로 둔다(기하 1:1).
auto sak::render_mask(Lines const &lines, Seg_lines const &segs)->Lines{
	Lines out;
	out.reserve(lines.size());

	for(std::string const &line : lines){
		std::string masked;
		masked.reserve(line.size());

		for(Segment const &s : segs[out.size()]){
			if(s.kind == Seg_kind::code){
				masked.append(line, s.col, s.len);
			}
			else{
				masked.append(s.len, '@');
			}
		}

		out.emplace_back( std::move(masked) );
	}

	return out;
}

auto sak::Kind_name(Seg_kind const k)->std::string{
	switch(k){
	case Seg_kind::comment:
		return "COMMENT";

	case Seg_kind::string_lit:
		return "STRING";

	case Seg_kind::char_lit:
		return "CHAR";

	case Seg_kind::raw_string:
		return "RAW_STRING";

	case Seg_kind::preproc:
		return "PREPROC";

	case Seg_kind::code:
		return "CODE";

	default:
		return "?";
	}
}

// 무효 세그먼트를 $KIND[고유번호][길이]$ 로, code 는 원문 그대로 직렬화한다.
auto sak::render_dump(Lines const &lines, Seg_lines const &segs)->Lines{
	Lines out;
	out.reserve(lines.size());

	int idx = 0;

	for(std::string const &line : lines){
		std::string text;

		for(Segment const &s : segs[out.size()]){
			if(s.kind == Seg_kind::code){
				text.append(line, s.col, s.len);
			}
			else{
				text += "$" + Kind_name(s.kind) + "[" + std::to_string(idx++) + "]";
				text += "[" + std::to_string(s.len) + "]$";
			}
		}

		out.emplace_back( std::move(text) );
	}

	return out;
}
