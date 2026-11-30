/*  SPDX-FileCopyrightText: (c) 2020 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include "check_internal.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace sak{
	static auto Closer_of(char const open)->char;

	static auto Ctrl_body(
		Lines const &mask, int const max_row, std::string const &word, int &row, int &col
	)->bool;

	static auto is_basic_type(std::string const &w)->bool;
	static auto Token_text(std::string const &mask, Tok_8_3 const &t)->std::string;
	static auto is_number_start(std::string const &mask, int const i)->bool;
	static auto Number_end(std::string const &mask, int const i)->int;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// §1.1 행 표시 폭 100 초과 (raw 행).
void sak::Check_width(std::string const &line, int const row, std::vector<Violation> &out){
	if( std::size_t const w = Display_width(line); w > 100 ){
		out.push_back( { row, 100, "1.1", "width " + std::to_string(w) + " > 100" } );
	}
}

// §1.3 들여쓰기 (raw 행) — 행 머리는 들여쓰기 단위(탭 하나 또는 공백 4칸, §8.2)의 나열이다.
// 단위에 못 든 남은 공백(1~3칸)은 위반. 공행은 들여쓰기가 아니므로(§9.4) 건너뛴다.
void sak::Check_indent(std::string const &line, int const row, std::vector<Violation> &out){
	if( Is_blank_row(line) ){
		return;
	}

	int p = 0;

	while( int const len = Indent_unit_at(line, p) ){
		p += len;
	}

	if(line[p] == ' '){
		out.push_back({ row, p, "1.3", "space in indentation" });
	}
}

// §8.3 잉여공백 — 개행 앞 공백은 잉여라 보존한다(§5.5 2칸 마커의 토대). v2.10 에서 §8 은
// 가상문자를 배제(§8.1)하고, 옛 '무효공백'은 소멸했다: 행 시작 공백은 §1.3 Check_indent,
// 4연속+는 §8.2 Check_space_run, 꼬리 탭은 §8.2 Check_tab_use 가 각각 담당하므로
// §8.3 는 별도 후행-공백 검사를 두지 않는다.

// §8.2 들여쓰기 이외 용도의 탭 (@마스크). 행 머리(탭·공백 4칸이 섞일 수 있다) 이후의 탭은 위반.
void sak::Check_tab_use(std::string const &mask, int const row, std::vector<Violation> &out){
	for(
		std::size_t p = mask.find( '\t', mask.find_first_not_of(" \t") );
		p != std::string::npos;
		p = mask.find('\t', p + 1)
	){
		out.push_back( { row, static_cast<int>(p), "8.2", "tab outside indentation" } );
	}
}

// §8.2 공백 4칸 이상 연속 (@마스크). 선두 들여쓰기 구역은 §1.3 소관이라 건너뛴다.
void sak::Check_space_run(std::string const &mask, int const row, std::vector<Violation> &out){
	for(
		std::size_t b = mask.find( ' ', mask.find_first_not_of(" \t") ), e;
		b != std::string::npos;
		b = mask.find(' ', e)
	){
		e = std::min( mask.find_first_not_of(' ', b), mask.size() );

		if(e - b >= 4){
			out.push_back( { row, static_cast<int>(b), "8.2", "4 or more consecutive spaces" } );
		}
	}
}

// 여는 괄호에 대응하는 닫는 괄호.
auto sak::Closer_of(char const open)->char{
	return open == '(' ? ')' : open == '[' ? ']' : '}';
}

// §8.5 한 행 안 중첩 괄호의 안쪽 공백 (@마스크). ( ) [ ] { } 만 대상.
// 같은 종류 중첩 단계로 n 결정: ()[] 는 n=단계, {} 는 n=단계+1.
// < > 와 [[ ]] 와 다중행 괄호는 제외(에이전트 몫). 짝이 어긋나면 그 행은 침묵한다.
// 내용 없는 괄호쌍(§8.5) — 안이 모두 공백이면 그 공백을 지우고(n=0, 중괄호도 예외 없음)
// 중첩 단계에도 세지 않는다. 문자가 곧바로 인접한 빈 쌍은 검사할 것이 없어 그대로 지나친다.
void sak::Check_inner_space(std::string const &mask, int const row, std::vector<Violation> &out){
	struct Frame{
		char open;
		int col, child;
	};

	struct Pair{
		int from, to, want;
		bool blank;
	};

	std::vector<Frame> stack;
	std::vector<Pair> pairs;

	for( int i = 0, n = static_cast<int>(mask.size()); i < n; ++i ){
		char const c = mask[i];

		if( mask.compare(i, 2, "[[") == 0 ){
			std::size_t const e = mask.find("]]", i + 2);

			if(e == std::string::npos){
				return;
			}

			i = static_cast<int>(e) + 1;
		}
		else if(c == '(' || c == '[' || c == '{'){
			stack.push_back({ c, i, -1 });
		}
		else if( (c == ')' || c == ']' || c == '}') && !stack.empty() ){
			if( c != Closer_of(stack.back().open) ){
				return;
			}

			Frame const top = stack.back();

			stack.pop_back();

			if(i == top.col + 1){
				continue;
			}

			bool const blank = static_cast<int>( mask.find_first_not_of(' ', top.col + 1) ) == i;
			int const stage = blank ? 0 : top.child + 1;

			pairs.push_back({ top.col, i, blank ? 0 : top.open == '{' ? stage + 1 : stage, blank });

			auto const  
				kin
				= std::find_if(
					stack.rbegin(), stack.rend(),
					[&top](Frame const &f)->bool{ return f.open == top.open; }
				)
			;

			if(!blank && kin != stack.rend() && stage > kin->child){
				kin->child = stage;
			}
		}
	}

	for(Pair const &pr : pairs){
		std::string const  
			msg
			= pr.blank
			? std::string("empty bracket pair must have no inner space")
			: "inner space must be " + std::to_string(pr.want)
		;

		int const  
			after = static_cast<int>( mask.find_first_not_of(' ', pr.from + 1) ) - (pr.from + 1),
			before = pr.to - 1 - static_cast<int>( mask.find_last_not_of(' ', pr.to - 1) )
		;

		if(after != pr.want){
			Push_fix(out, { row, pr.from, "8.5", msg }, Fix_kind::gap_right, pr.from + 1, pr.want);
		}

		if(before != pr.want){
			Push_fix(out, { row, pr.to, "8.5", msg }, Fix_kind::gap_left, pr.to, pr.want);
		}
	}
}

// 제어 키워드 word 의 본문이 시작하는 자리로 (row,col) 을 옮긴다. if/for/while/switch 는 조건
// ')' 다음을, do/else 는 키워드 다음을 본다(최대 max_row 행). 본문을 찾으면 true.
auto sak::Ctrl_body(
	Lines const &mask, int const max_row, std::string const &word, int &row, int &col
)->bool{
	if(word == "do" || word == "else"){
		return Next_code(mask, max_row, row, col);
	}

	return
		(word == "if" || word == "for" || word == "while" || word == "switch")
		&& Next_code(mask, max_row, row, col) && mask[row][col] == '('
		&& Match_paren(mask, max_row, row, col) && Next_code(mask, max_row, row, ++col)
	;
}

// §3 제어문 중괄호 강제 (@마스크 + 인접 행). 키워드 다음 본문이 '{' 인지 본다.
// while(...); 는 직전 '}' 가 do 블록을 닫으면 do-while 꼬리라 합법, 아니면 위반(빈본문 while).
void sak::Check_ctrl_brace(Lines const &mask, int const row, std::vector<Violation> &out){
	std::string const &line = mask[row];
	int const max_row = std::min( row + 4, static_cast<int>(mask.size()) - 1 );

	for( int i = 0, len = static_cast<int>(line.size()); i < len; ){
		if( !Word_starts_at(line, i) ){
			++i;

			continue;
		}

		std::string const word = Word_at(line, i);
		int br = row, bc = i + static_cast<int>(word.size());

		if( Ctrl_body(mask, max_row, word, br, bc) ){
			char const body = mask[br][bc];

			bool const  
				legal
				= word == "while" && body == ';' ? Is_do_tail(mask, row, i)
				: word == "else" && body != '{' ? Word_at(mask[br], bc) == "if"
				: body == '{'
			;

			if(!legal){
				out.push_back({ row, i, "3", word + " needs braces" });
			}
		}

		i += static_cast<int>(word.size());
	}
}

// §8.4 부착 법칙 — 비기호형 토큰과 괄호의 간격 (@마스크, 같은 행).
// 여는 괄호는 앞의 피연산 표현을 피연산자로 갖는 단방향 기호형 토큰이다(§4 여는 괄호의
// 신분) — 아래 규칙들은 전부 그 신분의 귀결이라 키워드·이름·닫는 괄호를 가리지 않는 일반형이다.
// 단어 다음 여는괄호 ((·[·{) 사이의 공백 = 위반.
// 닫는괄호 ())·]·}) 다음에 단어가 무공백으로 붙으면 = 위반.
// 인접한 두 단어 사이 공백은 정확히 한 칸(v2.2.0).
// 닫는괄호 다음에 여는괄호가 오면 그 사이 공백 = 위반(v2.2.0) — 앞의 닫는 괄호까지를 하나의
// 피연산 토큰으로 보고 그 뒤에서 새 괄호가 열리는 자리다(호출·첨자의 연쇄, 람다).
// 꺾쇠 < > 는 비교/꺾쇠 모호성 탓에 sak 보수 영역에서 제외(§5.1·범주 4).
void sak::Check_word_paren_space(
	std::string const &mask, int const row, std::vector<Violation> &out
){
	int const n = static_cast<int>(mask.size());

	auto const is_open_f = [](char const ch)->bool{ return ch == '(' || ch == '[' || ch == '{'; };
	auto const is_close_f = [](char const ch)->bool{ return ch == ')' || ch == ']' || ch == '}'; };

	auto const  
		skip_f
		= [&mask](int const from, char const *set)->int{
			return static_cast<int>(  std::min( mask.find_first_not_of(set, from), mask.size() )  );
		}
	;

	for( int p = skip_f(0, " \t"); p < n; ){
		if( is_word_char(mask[p]) ){
			int const  
				e
				= static_cast<int>(
					std::find_if_not(mask.cbegin() + p, mask.cend(), is_word_char) - mask.cbegin()
				),
				q = skip_f(e, " ")
			;

			if( q > e && q < n && is_open_f(mask[q]) ){
				Push_fix(
					out, { row, e, "8.4", "space between word and opening bracket" },
					Fix_kind::gap_right, e, 0
				);
			}

			if( q - e > 1 && q < n && is_word_char(mask[q]) ){
				Push_fix(
					out, { row, e, "8.4", "words must be separated by exactly one space" },
					Fix_kind::gap_right, e, 1
				);
			}

			p = e;

			continue;
		}

		if( is_close_f(mask[p]) ){
			if( p + 1 < n && is_word_char(mask[p + 1]) ){
				Push_fix(
					out, { row, p + 1, "8.4", "missing space between closing bracket and word" },
					Fix_kind::gap_left, p + 1, 1
				);
			}

			if( int const q = skip_f(p + 1, " "); q > p + 1 && q < n && is_open_f(mask[q]) ){
				Push_fix(
					out, { row, p + 1, "8.4", "no space between closing and opening bracket" },
					Fix_kind::gap_right, p + 1, 0
				);
			}
		}

		++p;
	}
}

// §4.3 절 연쇄의 응집·분리 (@마스크). `else`·`catch`, 그리고 do 블록 꼬리 `while` 은 앞 블록의
// 닫는 `}` 와 가상연산자 `▽` 로 이어진다. 본체가 다중행이면 `▽` 가 개행하므로 이 토큰은 `}` 의
// 다음 행 머리에 와야 하고(같은 행 응집=위반), 본체가 단일행이면 `▽` 가 개행하지 않으므로 `}` 와
// 한 행에 응집해야 한다(다음 행 분리=위반). 판정은 그 `}` 의 짝 `{` 이 다른 행인지(다중행 본체)로만
// 한다 — 짝을 못 찾거나 앞이 `}` 가 아니면 보수적으로 침묵한다(매크로·불완전). 행머리 이어감인데
// 행머리에 주석·리터럴 꼬리(@)가 끼면 §2 인접이라 역시 침묵한다.
void sak::Check_continuation_cohesion(
	Lines const &mask, int const row, std::vector<Violation> &out
){
	std::string const &m = mask[row];

	for( int c = 0, n = static_cast<int>(m.size()); c < n; ++c ){
		if( !Word_starts_at(m, c) ){
			continue;
		}

		std::string const w = Word_at(m, c);
		int pr = row, pc = c - 1;

		bool const  
			clause
			= w == "else" || w == "catch" || ( w == "while" && Is_do_tail(mask, row, c) )
		;

		if( !clause || !Prev_significant(mask, pr, pc) || mask[pr][pc] != '}' ){
			continue;
		}

		bool const glued = pr == row;
		int br = pr, bc = pc;

		if(
			(  !glued && static_cast<int>( m.find_first_not_of(" \t") ) != c  )
			|| !Match_brace_back(mask, br, bc)
		){
			continue;
		}

		if( glued == (br != pr) ){
			out.push_back(
				{
					row, c, "4.3",
					"'" + w
					+ (
						glued
						? "' after a multi-line body: move it to the next line"
						: "' after a single-line body: cohere it on the '}' line"
					)
				}
			);
		}
	}
}

auto sak::is_number_start(std::string const &mask, int const i)->bool{
	auto const  
		digit_f
		= [&mask](int const k)->bool{
			return
				k < static_cast<int>(mask.size())
				&& std::isdigit( static_cast<unsigned char>(mask[k]) )
			;
		}
	;

	return digit_f(i) || ( mask[i] == '.' && digit_f(i + 1) );
}

auto sak::Number_end(std::string const &mask, int const i)->int{
	int const n = static_cast<int>(mask.size());
	int k = i + 1;

	for(; k < n; ++k){
		char const c = mask[k], prev = mask[k - 1];

		bool const  
			exp_mark = std::string_view("eEpP").find(prev) != std::string_view::npos,
			sign = (c == '+' || c == '-') && exp_mark,
			digit_sep = c == '\'' && k + 1 < n && is_word_char(mask[k + 1])
		;

		if( !is_word_char(c) && c != '.' && !sign && !digit_sep ){
			break;
		}
	}

	return k;
}

// @마스크 한 행을 토큰열로 변환. 더 긴 모양 우선 매칭, 의심 자리는 모두 skip.
// CUDA <<< >>> 와 [[ ]] 는 한 덩이 괄호로 본다(§5). `::` 는 범위해결(양방향)과 전역(단방향)
// 분리가 의미적이라, && << >> 는 분류 모호(우값참조·템플릿 닫힘·스트림 vs 시프트)라,
// * & + - < > : ! ~ 등 분류 의존 1문자 토큰은 문맥이 필요해 모두 skip.
auto sak::Tokenize_8_3(std::string const &mask)->std::vector<Tok_8_3>{
	struct Shape{
		std::string_view text;
		Tk_cls cls;
	};

	static Shape constexpr  
		Shapes[]
		= {
			{ "<<<", Tk_cls::open_b }, { ">>>", Tk_cls::close_b },
			{ "[[", Tk_cls::open_b }, { "]]", Tk_cls::close_b },
			{ "(", Tk_cls::open_b }, { "[", Tk_cls::open_b }, { "{", Tk_cls::open_b },
			{ ")", Tk_cls::close_b }, { "]", Tk_cls::close_b }, { "}", Tk_cls::close_b },
			{ "->*", Tk_cls::bin_ns }, { "<=>", Tk_cls::bin_s },
			{ "<<=", Tk_cls::bin_s }, { ">>=", Tk_cls::bin_s }, { "...", Tk_cls::skip },
			{ "::", Tk_cls::skip },
			{ "==", Tk_cls::bin_s }, { "!=", Tk_cls::bin_s }, { "<=", Tk_cls::bin_s },
			{ ">=", Tk_cls::bin_s }, { "||", Tk_cls::bin_s },
			{ "++", Tk_cls::inc_dec }, { "--", Tk_cls::inc_dec },
			{ "+=", Tk_cls::bin_s }, { "-=", Tk_cls::bin_s }, { "*=", Tk_cls::bin_s },
			{ "/=", Tk_cls::bin_s }, { "%=", Tk_cls::bin_s }, { "&=", Tk_cls::bin_s },
			{ "^=", Tk_cls::bin_s }, { "|=", Tk_cls::bin_s },
			{ "->", Tk_cls::bin_ns }, { ".*", Tk_cls::bin_ns },
			{ "&&", Tk_cls::skip }, { "<<", Tk_cls::skip }, { ">>", Tk_cls::skip },
			{ ";", Tk_cls::sep }, { ",", Tk_cls::sep }, { ".", Tk_cls::bin_ns },
			{ "?", Tk_cls::bin_s }, { "=", Tk_cls::bin_s }, { "/", Tk_cls::bin_s },
			{ "%", Tk_cls::bin_s }, { "|", Tk_cls::bin_s }, { "^", Tk_cls::bin_s }
		}
	;

	std::vector<Tok_8_3> out;

	for( int i = 0, n = static_cast<int>(mask.size()); i < n; ){
		if(mask[i] == ' ' || mask[i] == '\t' || mask[i] == '@'){
			++i;

			continue;
		}

		Tok_8_3 const  
			t
			= [&mask, i]()->Tok_8_3{
				if( is_number_start(mask, i) ){
					return{ i, Number_end(mask, i) - i, Tk_cls::word };
				}

				if( is_word_char(mask[i]) ){
					auto const end = std::find_if_not(mask.cbegin() + i, mask.cend(), is_word_char);

					return{ i, static_cast<int>(end - mask.cbegin()) - i, Tk_cls::word };
				}

				auto const  
					s
					= std::find_if(
						std::begin(Shapes), std::end(Shapes),
						[&mask, i](Shape const &x)->bool{
							return mask.compare(i, x.text.size(), x.text) == 0;
						}
					)
				;

				return
					s == std::end(Shapes) ? Tok_8_3{ i, 1, Tk_cls::skip }
					: Tok_8_3{ i, static_cast<int>(s->text.size()), s->cls }
				;
			}()
		;

		out.push_back(t);
		i += t.len;
	}

	return out;
}

// §8.4 문맥 불변 토큰의 단일행 공백 검사 (@마스크).
// 그룹별 규칙:
//   sep `;` `,`     — 앞 공백 0, 뒤 공백 ≥ 1 (다음 토큰이 close_b·sep이면 skip).
//   bin_ns . -> .* ->*  — 양쪽 공백 0. 단 좌/우 토큰이 같은 행에 없거나 분류가
//                          word/괄호가 아니면 그 쪽은 검사 제외(낫괄호·다중행 영역 양보).
//   bin_s 양쪽 공백 토큰 — 양쪽 공백 ≥ 1. 좌/우가 word·close_b/open_b 가 아닌
//                          기호형이면 그 쪽 검사 제외(연쇄·단항 영역 양보).
//   inc_dec ++ --    — 한 쪽은 0(피연산자 부착). 양쪽 모두 공백 > 0 이면 위반.
// 괄호 경계 투명성(§5.3): 단일행 괄호 안 첫·마지막 토큰은 감싸는 괄호를 인접 토큰으로 보지 않음.
// `operator =`·`operator ==`·`operator,` 등 `operator` 키워드 뒤 첫 기호형은 오버로드 함수명의
// 일부이므로 §8.4 검사 영역 밖이다.
void sak::Check_token_space(
	std::string const &mask, int const row, std::vector<Violation> &out
){
	std::vector<Tok_8_3> const toks = Tokenize_8_3(mask);
	int const n = static_cast<int>(toks.size());

	auto const  
		gap_before_f
		= [&mask, &toks](int const i)->int{
			int const col = toks[i].col;

			return
				col - 1
				- static_cast<int>( std::string_view(mask).substr(0, col).find_last_not_of(' ') )
			;
		}
	;

	auto const  
		gap_after_f
		= [&mask, &toks](int const i)->int{
			std::string_view const tail = std::string_view(mask).substr(toks[i].col + toks[i].len);

			return static_cast<int>(  std::min( tail.find_first_not_of(' '), tail.size() )  );
		}
	;

	for(int i = 0; i < n; ++i){
		Tok_8_3 const &t = toks[i];
		bool const has_l = i > 0, has_r = i + 1 < n;

		if( has_l && Token_text(mask, toks[i - 1]) == "operator" ){
			continue;
		}

		Tk_cls const  
			left_cls = has_l ? toks[i - 1].cls : Tk_cls::skip,
			right_cls = has_r ? toks[i + 1].cls : Tk_cls::skip
		;

		bool const  
			eff_l = has_l && left_cls != Tk_cls::open_b,
			eff_r = has_r && right_cls != Tk_cls::close_b,
			l_operand = left_cls == Tk_cls::word || left_cls == Tk_cls::close_b,
			r_operand = right_cls == Tk_cls::word || right_cls == Tk_cls::open_b
		;

		switch(t.cls){
		case Tk_cls::sep:
			{
				// `for(init;;++itr2)` 처럼 `;` 두 개가 연속하면 그 사이는 공백 1 필수 —
				// 종결할 내용이 비어 부착 요구가 소멸하고 기본 간격이 남는다(§8.4).
				// `,` 끼리·`,`+`;` 혼합은 일반 SEP 룰을 그대로 따른다.
				bool const  
					semi_chain
					= mask[t.col] == ';' && left_cls == Tk_cls::sep
					&& mask[ toks[i - 1].col ] == ';'
				;

				if( eff_l && !semi_chain && gap_before_f(i) > 0 ){
					Push_fix(
						out, { row, t.col, "8.4", "no space before separator" },
						Fix_kind::gap_left, t.col, 0
					);
				}

				if( eff_l && semi_chain && gap_before_f(i) == 0 ){
					Push_fix(
						out, { row, t.col, "8.4", "space required between consecutive ';'" },
						Fix_kind::gap_left, t.col, 1
					);
				}

				if( eff_r && right_cls != Tk_cls::sep && gap_after_f(i) == 0 ){
					Push_fix(
						out, { row, t.col + t.len, "8.4", "space required after separator" },
						Fix_kind::gap_right, t.col + t.len, 1
					);
				}
			}

			break;

		case Tk_cls::bin_ns:
			if(!has_l || !has_r){
				break;
			}

			if( eff_l && l_operand && gap_before_f(i) > 0 ){
				Push_fix(
					out, { row, t.col, "8.4", "no space before '.','->','.*','->*'" },
					Fix_kind::gap_left, t.col, 0
				);
			}

			if( eff_r && r_operand && gap_after_f(i) > 0 ){
				Push_fix(
					out, { row, t.col + t.len, "8.4", "no space after '.','->','.*','->*'" },
					Fix_kind::gap_right, t.col + t.len, 0
				);
			}

			break;

		case Tk_cls::bin_s:
			if( eff_l && l_operand && gap_before_f(i) == 0 ){
				Push_fix(
					out, { row, t.col, "8.4", "space required before binary operator" },
					Fix_kind::gap_left, t.col, 1
				);
			}

			if( eff_r && r_operand && gap_after_f(i) == 0 ){
				Push_fix(
					out, { row, t.col + t.len, "8.4", "space required after binary operator" },
					Fix_kind::gap_right, t.col + t.len, 1
				);
			}

			break;

		case Tk_cls::inc_dec:
			if( eff_l && eff_r && gap_before_f(i) > 0 && gap_after_f(i) > 0 ){
				out.push_back({ row, t.col, "8.4", "'++'/'--' must attach to operand" });
			}

			break;

		default:
			break;
		}
	}
}

// §3 금지 키워드 typedef/goto (@마스크, 단어 경계).
void sak::Check_banned(std::string const &mask, int const row, std::vector<Violation> &out){
	static std::string const Banned[] = { "typedef", "goto" };

	for(std::string const &kw : Banned){
		for(
			std::size_t pos = mask.find(kw);
			pos != std::string::npos;
			pos = mask.find(kw, pos + 1)
		){
			if(
				std::size_t const end = pos + kw.size();
				( pos == 0 || !is_word_char(mask[pos - 1]) )
				&& ( end >= mask.size() || !is_word_char(mask[end]) )
			){
				out.push_back( { row, static_cast<int>(pos), "3", "banned keyword: " + kw } );
			}
		}
	}
}

// §3 키워드 위치 후보 — 기본 타입 키워드(닫힌 집합).
auto sak::is_basic_type(std::string const &w)->bool{
	static char const * const  
		Types[]
		= {
			"void", "bool", "char", "char8_t", "char16_t", "char32_t", "wchar_t",
			"short", "int", "long", "float", "double", "signed", "unsigned", "auto"
		}
	;

	return std::find( std::begin(Types), std::end(Types), w ) != std::end(Types);
}

// 토큰 t 의 @마스크상 텍스트.
auto sak::Token_text(std::string const &mask, Tok_8_3 const &t)->std::string{
	return mask.substr(t.col, t.len);
}

// §3 키워드 위치 — const/volatile/constexpr 후위, static/inline 전위 (@마스크, 단일행).
// 무위양성 유지를 위해 *기본 타입 키워드와 인접한* 자동 확정분만 잡는다(사용자 정의 타입
// 인접·다중행 선언은 서브에이전트 몫).
//   `const|volatile|constexpr` + 기본타입  → 한정자가 타입 앞 = 서향 위반.
//   기본타입 + `static|inline`             → 스토리지 지정자가 타입 뒤 = 위반.
// `if constexpr` 는 constexpr 뒤가 '(' 라 단어쌍이 아니어서 자연히 제외된다.
void sak::Check_keyword_position(
	std::string const &mask, int const row, std::vector<Violation> &out
){
	std::vector<Tok_8_3> const toks = Tokenize_8_3(mask);

	for( int i = 0, n = static_cast<int>(toks.size()); i + 1 < n; ++i ){
		if(toks[i].cls != Tk_cls::word || toks[i + 1].cls != Tk_cls::word){
			continue;
		}

		std::string const w0 = Token_text(mask, toks[i]), w1 = Token_text(mask, toks[i + 1]);

		if( (w0 == "const" || w0 == "volatile" || w0 == "constexpr") && is_basic_type(w1) ){
			out.push_back(
				{ row, toks[i].col, "3", "const/volatile/constexpr must follow its type" }
			);
		}
		else if( is_basic_type(w0) && (w1 == "static" || w1 == "inline") ){
			out.push_back({ row, toks[i + 1].col, "3", "static/inline must precede its type" });
		}
	}
}

// §3 단항 연산자 병기 — `- -x`/`+ +x` 처럼 같은 단항 부호가 공백으로 갈린 자리 (@마스크, 단일행).
// 붙이면 `--`/`++` 가 되어 의미가 바뀌므로 괄호로 구분해야 한다(`-(-x)`).
// 첫 부호가 단항임이 어휘적으로 확실한 자리(직전이 여는괄호·구분자·양쪽공백 이항연산자)에서만
// 확정한다. 직전이 피연산자(식별자·닫는괄호 등)면 이항일 수 있어 서브에이전트 몫.
void sak::Check_unary_juxtaposition(
	std::string const &mask, int const row, std::vector<Violation> &out
){
	std::vector<Tok_8_3> const toks = Tokenize_8_3(mask);

	for( int i = 1, n = static_cast<int>(toks.size()); i + 1 < n; ++i ){
		char const sign = mask[ toks[i].col ];
		Tk_cls const left = toks[i - 1].cls;

		if(
			toks[i].len == 1 && toks[i + 1].len == 1
			&& (sign == '-' || sign == '+') && mask[ toks[i + 1].col ] == sign
			&& (left == Tk_cls::open_b || left == Tk_cls::sep || left == Tk_cls::bin_s)
		){
			out.push_back(
				{ row, toks[i].col, "3", "unary operators need parentheses, not space" }
			);
		}
	}
}
