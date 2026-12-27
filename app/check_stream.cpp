/*  SPDX-FileCopyrightText: (c) 2020 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include "check_internal.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <string>
#include <tuple>
#include <vector>

namespace sak{
	struct Shield;

	static auto Is_no_space_bidir(std::string const &t)->bool;
	static auto Is_bracket_cls(Adj_cls const c)->bool;
	static auto Breaks_around(std::vector<Adj_tok> const &toks, int const i)->bool;
	static auto Shielded(std::vector<Shield> const &shields, Adj_tok const &t)->bool;
	static auto Var_decl_close_semi(std::string const &m, int const from)->int;

	static auto Closes_ternary(std::vector<Adj_tok> const &toks, int const colon)->bool;

	static auto Colon_inline_body(
		std::vector<Adj_tok> const &toks, int const colon, int const last
	)->int;

	static auto Build_shields(
		Lines const &mask, std::vector<Adj_tok> const &toks,
		std::vector<Bk_pair> const &pairs, std::vector<Angle_pair> const &angles
	)->std::vector<Shield>;

	static auto Expr_inner_rows(
		int const rows, std::vector<Bk_pair> const &pairs, std::vector<Angle_pair> const &angles
	)->std::vector<char>;

	static auto Brace_opens_statement_scope(Lines const &mask, Bk_pair const &p)->bool;
	static auto is_declaration_modifier(std::string const &w)->bool;
	static auto is_typeless_declarator(std::vector<Adj_tok> const &toks, int const first)->bool;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// 차폐 구간 — 단일행 괄호(낫괄호 포함)의 안쪽. 그 안의 토큰은 하나의 피연산 토큰에 속하므로
// 개행 우선순위를 갖지 않는다(§6.2).
struct sak::Shield{
	int row, lo, hi;
};
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// 좌우 모두 붙여 쓰는 양방향 토큰(개행 우선순위가 산술 이항연산자보다 낮은 것들, §8.4).
auto sak::Is_no_space_bidir(std::string const &t)->bool{
	return t == "::" || t == "." || t == "->" || t == ".*" || t == "->*";
}

// 괄호류(꺾쇠 포함) 토큰의 분류인가.
auto sak::Is_bracket_cls(Adj_cls const c)->bool{
	return
		c == Adj_cls::open_b || c == Adj_cls::close_b
		|| c == Adj_cls::angle_open || c == Adj_cls::angle_close
	;
}

// i 번째 토큰의 앞이나 뒤에 개행이 있는가 — 행의 마지막 토큰 뒤에는 개행이 있다(파일의 마지막
// 토큰도 마찬가지다).
auto sak::Breaks_around(std::vector<Adj_tok> const &toks, int const i)->bool{
	int const row = toks[i].row;

	return
		(i > 0 ? toks[i - 1].row != row : row > 0)
		|| i + 1 >= static_cast<int>(toks.size()) || toks[i + 1].row != row
	;
}

// t 가 어느 차폐 구간 안에 있는가.
auto sak::Shielded(std::vector<Shield> const &shields, Adj_tok const &t)->bool{
	return
		std::any_of(
			shields.cbegin(), shields.cend(),
			[&t](Shield const &s)->bool{ return t.row == s.row && t.col > s.lo && t.col < s.hi; }
		)
	;
}

// §8.4 — 표기 판정으로 분류된 문맥 의존 토큰의 공백.
//
// 표기가 곧 분류이므로(표기 판정), 어느 분류의 합법 표기와도 맞지 않는 자리(unresolved)는 그 자체로
// 위반이다. 반면 분류가 표기가 아니라 **이웃의 정체**로 정해지는 토큰(`+` `-` `::` `:` `!` `~`
// `<<`)은 표기가 그 분류의 요구와 어긋날 수 있어 따로 검사한다.
//
// 자동교정 힌트는 달지 않는다 — 이 자리의 공백은 분류를 싣는 신호여서, 기계가 그 유무를 뒤집는
// 것은 서식 교정이 아니라 코드의 의미 선언을 바꾸는 일이다(신호 공백 불가침).
//
// 꺾쇠는 괄호라 §5.4·§5.7·§8.4·§8.5 이 맡는다. §8.4 는 **단일행 상태**의 공백만 정하므로, 무공백
// 양방향 토큰이 개행되면(§9.1 에 따라 넣은 공백이 유지된다) 다른 행의 이웃 쪽은 보지 않는다.
// 라벨 콜론은 왼쪽 피연산자에 붙고, 나머지 단방향은 오른쪽 피연산자에 붙는다. 단방향의 반대쪽은
// 앞 토큰이 단어(키워드 포함)일 때만 본다 — 앞이 기호형이면 그 토큰 자신의 규칙이 그 공백을 이미
// 정한다(중복 보고 회피). 피연산 기호형 토큰은 비기호형 토큰과 인접할 때 그 사이에 공백을 둔다.
void sak::Check_adjudicated_space(
	std::vector<Adj_tok> const &toks, std::vector<Violation> &out
){
	auto const  
		says_f
		= [&out](Adj_tok const &t, std::string const &what){
			out.push_back({ t.row, t.col, "8.4", "'" + t.text + "': " + what });
		}
	;

	auto const  
		text_at_f
		= [&toks](int const k)->bool{
			return k >= 0 && (toks[k].cls == Adj_cls::word || toks[k].cls == Adj_cls::lit);
		}
	;

	for(Adj_tok const &t : toks){
		if(
			t.lex != Tk_cls::skip || t.cls == Adj_cls::word || t.cls == Adj_cls::lit
			|| t.cls == Adj_cls::angle_open || t.cls == Adj_cls::angle_close
		){
			continue;
		}

		if(t.cls == Adj_cls::unresolved){
			says_f(t, "spacing matches no legal token class");
		}
		else if(t.cls == Adj_cls::bidir){
			bool const tight = Is_no_space_bidir(t.text);

			bool const  
				far_l = tight && t.el >= 0 && toks[t.el].row != t.row,
				far_r = tight && t.er >= 0 && toks[t.er].row != t.row
			;

			if( t.el >= 0 && !far_l && (tight ? t.gl > 0 : t.gl == 0) ){
				says_f(t, "binary operator spacing on the left");
			}

			if( t.er >= 0 && !far_r && (tight ? t.gr > 0 : t.gr == 0) ){
				says_f(t, "binary operator spacing on the right");
			}
		}
		else if(t.cls == Adj_cls::unidir && t.text == ":"){
			if(t.er >= 0 && t.gr == 0){
				out.push_back({ t.row, t.col, "8.4", "':': label colon needs a space after it" });
			}
		}
		else if(t.cls == Adj_cls::unidir && t.text != "..."){
			if(t.er >= 0 && t.gr > 0 && t.text != "++" && t.text != "--"){
				says_f(t, "unary operator must attach to its operand");
			}

			if(t.el >= 0 && t.gl == 0 && toks[t.el].cls == Adj_cls::word){
				says_f(t, "space required before this unary operator");
			}
		}
		else if(t.cls == Adj_cls::operand_like){
			if( text_at_f(t.el) && t.gl == 0 ){
				says_f(t, "operand-like token needs a space on the left");
			}

			if( text_at_f(t.er) && t.gr == 0 ){
				says_f(t, "operand-like token needs a space on the right");
			}
		}
	}
}

// §9.1 — 개행 우선순위가 부여된 기호형 토큰이 다중행 상태로 갈 때의 형태.
//
// 단일행 상태를 기준으로 앞쪽 공백을 개행으로 치환하므로, 앞뒤에 공백을 두는 **양방향 토큰은
// 다음 행을 이끈다**(제 행 끝에 남을 수 없다). 앞쪽에 공백이 없는 **구분자 `,` 는 뒤쪽이
// 치환되어 제 행에 남는다**(다음 행을 이끌 수 없다). 앞뒤 모두 공백이 없는 양방향(`::` `.` `->`)
// 은 앞뒤에 공백을 넣은 뒤 같은 방식을 적용하므로, 개행 후에도 그 공백이 유지된다.
//
// 세미콜론과 괄호(꺾쇠 포함)의 자리는 §5.4·§5.5 가 정하므로 여기서 보지 않는다.
// 용의 위에 선 판정은 그 판정보다 확실할 수 없으므로 함께 용의로 내린다.
// `:`(상속·생성자 멤버초기화·enum 기반 타입)와 `->`(후행반환)는 §5.5 낫괄호의 여는 키워드다.
// 낫괄호가 다중행이면 그 여는 쪽은 행의 마지막에 와야 하므로(§5.4), 행 끝에 선 것이 곧 정본이다.
// 이 두 토큰의 자리는 §5.5 검사가 맡는다.
void sak::Check_break_form(std::vector<Adj_tok> const &toks, std::vector<Violation> &out){
	for( int i = 0, n = static_cast<int>(toks.size()); i < n; ++i ){
		Adj_tok const &t = toks[i];

		if( t.prio == Prio::none || t.cls == Adj_cls::semi || Is_bracket_cls(t.cls) ){
			continue;
		}

		bool const  
			line_final = i + 1 < n && toks[i + 1].row != t.row,
			line_first = i > 0 && toks[i - 1].row != t.row,
			bidir = t.cls == Adj_cls::bidir && t.text != ":" && t.text != "->"
		;

		V_cat const cat = t.suspect ? V_cat::suspect : V_cat::violation;

		if(bidir && line_final){
			out.push_back(
				{
					t.row, t.col, "9.1",
					"'" + t.text + "': binary operator must lead the next line, not trail this one",
					Fix_kind::none, 0, 0, cat
				}
			);
		}
		else if(t.cls == Adj_cls::comma && line_first){
			out.push_back(
				{ t.row, t.col, "9.1", "',': separator must stay on the line it ends" }
			);
		}
		else if(
			bidir && line_first && Is_no_space_bidir(t.text)
			&& i + 1 < n && toks[i + 1].row == t.row && t.gr == 0
		){
			out.push_back(
				{
					t.row, t.col, "9.1",
					"'" + t.text + "': the space inserted for the break must be kept after it",
					Fix_kind::none, 0, 0, cat
				}
			);
		}
	}
}

// 다중행 타입의 닫는 행에서, 타입이 끝난 지점(from) 뒤가 단일행 변수 선언 낫괄호(선언자
// 나열 + 같은 행의 종결 `;`)이면 그 `;` 의 열을 돌려준다. 아니면 -1. 선언자 머리는 식별자와
// `*`·`&`·`(` 만 인정하고, `;` 는 괄호 깊이 0 에서 찾는다.
auto sak::Var_decl_close_semi(std::string const &m, int const from)->int{
	std::size_t const head = m.find_first_not_of(" \t", from);

	if(
		head == std::string::npos || head == static_cast<std::size_t>(from)
		|| ( !is_word_char(m[head]) && m[head] != '*' && m[head] != '&' && m[head] != '(' )
	){
		return -1;
	}

	for( int i = static_cast<int>(head), n = static_cast<int>(m.size()), depth = 0; i < n; ++i ){
		if(m[i] == '(' || m[i] == '[' || m[i] == '{'){
			++depth;
		}
		else if( (m[i] == ')' || m[i] == ']' || m[i] == '}') && depth-- == 0 ){
			return -1;
		}
		else if(m[i] == ';' && depth == 0){
			return i;
		}
	}

	return -1;
}

auto sak::Closes_ternary(std::vector<Adj_tok> const &toks, int const colon)->bool{
	for(int k = colon - 1, colons = 0; k >= 0; --k){
		std::string const &x = toks[k].text;

		if(toks[k].cls == Adj_cls::semi || x == "{" || x == "}"){
			return false;
		}

		if(x == ":"){
			++colons;
		}
		else if(x == "?" && colons-- == 0){
			return true;
		}
	}

	return false;
}

auto sak::Colon_inline_body(
	std::vector<Adj_tok> const &toks, int const colon, int const last
)->int{
	if( Closes_ternary(toks, colon) ){
		return -1;
	}

	bool const ctor = colon > 0 && toks[colon - 1].text == ")";

	auto const  
		close_f
		= [&toks, last](int const open)->int{
			for(int j = open, depth = 0; j <= last; ++j){
				if(toks[j].cls == Adj_cls::open_b){
					++depth;
				}
				else if(toks[j].cls == Adj_cls::close_b && --depth == 0){
					return j;
				}
			}

			return -1;
		}
	;

	for(int j = colon + 1; j <= last; ++j){
		Adj_tok const &t = toks[j];

		if(t.cls == Adj_cls::semi || t.cls == Adj_cls::close_b){
			return -1;
		}

		if(t.cls != Adj_cls::open_b){
			continue;
		}

		int const close = close_f(j);

		if(close < 0){
			return -1;
		}

		bool const  
			ends_row = close == last || (close + 1 == last && toks[last].cls == Adj_cls::semi),
			member_init = ctor && toks[j - 1].cls == Adj_cls::word
		;

		if(t.text == "{" && ends_row && !member_init){
			return j;
		}

		j = close;
	}

	return -1;
}

// §6.2 — 단일행 괄호(실괄호·낫괄호)의 안은 통째로 하나의 피연산 토큰이라 개행 경쟁에
// 노출되지 않는다. 경쟁 판정이 보지 말아야 할 안쪽 구간들을 차폐면으로 모은다.
//   · 단일행 실괄호·꺾쇠의 안.
//   · 변수 선언문의 단일행 낫괄호 — 다중행 타입(인라인 타입 정의 `}`, 꺾쇠 타입의 `>::사슬`)이
//     끝난 뒤부터 같은 행의 종결 `;` 까지. 안의 구분자·초기화자는 경쟁에 노출되지 않는다.
//   · 단일행 콜론 낫괄호 — `:` 다음부터 그 행을 닫는 `{` 까지.
auto sak::Build_shields(
	Lines const &mask, std::vector<Adj_tok> const &toks,
	std::vector<Bk_pair> const &pairs, std::vector<Angle_pair> const &angles
)->std::vector<Shield>{
	std::vector<Shield> shields;

	for(Bk_pair const &p : pairs){
		if(p.o_row == p.c_row){
			shields.push_back({ p.o_row, p.o_col, p.c_col });
		}
	}

	for(Angle_pair const &a : angles){
		if(a.o_row == a.c_row){
			shields.push_back({ a.o_row, a.o_col, a.c_col });
		}
	}

	for(Bk_pair const &p : pairs){
		if(
			int const semi
				= p.o_row != p.c_row && Is_inline_type_close(mask, p)
				? Var_decl_close_semi(mask[p.c_row], p.c_col + p.c_len) : -1
			;
			semi >= 0
		){
			shields.push_back({ p.c_row, p.c_col, semi });
		}
	}

	for(Angle_pair const &a : angles){
		if(
			int const chain = a.o_row != a.c_row ? Angle_chain_end(mask[a.c_row], a.c_col + 1) : -1,
				semi = chain < 0 ? -1 : Var_decl_close_semi(mask[a.c_row], chain)
			;
			semi >= 0
		){
			shields.push_back({ a.c_row, a.c_col, semi });
		}
	}

	for( int i = 0, n = static_cast<int>(toks.size()); i < n; ++i ){
		if(toks[i].cls != Adj_cls::bidir || toks[i].text != ":"){
			continue;
		}

		int last = i;

		while(last + 1 < n && toks[last + 1].row == toks[i].row){
			++last;
		}

		if(last > i && toks[last].cls == Adj_cls::open_b && toks[last].text == "{"){
			shields.push_back({ toks[i].row, toks[i].col, toks[last].col });
		}
		else if( int const body = Colon_inline_body(toks, i, last); body >= 0 ){
			shields.push_back({ toks[i].row, toks[i].col, toks[body].col });
		}
	}

	return shields;
}

// §9.2 — 개행 경쟁 범위.
//
// 다중행 상태의 기호형 토큰·괄호는, 자기 경쟁 범위 안에 **자기보다 개행 우선순위가 높은 단일행
// 상태의** 토큰·괄호를 가져선 안 된다. 경쟁 범위는 기호형 토큰이면 인접한 개행이 있는 행과 그
// 다음 행, 다중행 괄호면 여는 행과 닫는 행, 세미콜론이면 자기 행뿐이다.
//
// 단일행 괄호 안은 통째로 하나의 피연산 토큰이라(§6.2) 경쟁에 노출되지 않는다 — 생성자
// 멤버초기화 리스트·상속 리스트·변수 선언문처럼 단일행 낫괄호를 이루는 자리도
// 마찬가지다(§5.5). 다중행 괄호의 여닫는 토큰만 괄호 우선순위를 갖고(단일행 괄호는 갖지 않는다),
// 괄호의 다중행 상태는 그 짝이 여러 행에 걸쳤는지로 본다.
void sak::Check_break_competition(
	Lines const &mask, std::vector<Adj_tok> const &toks,
	std::vector<Bk_pair> const &pairs, std::vector<Angle_pair> const &angles,
	std::vector<Violation> &out
){
	int const n = static_cast<int>(toks.size());
	std::vector<Shield> const shields = Build_shields(mask, toks, pairs, angles);

	auto const  
		ml_bracket_f
		= [&pairs, &angles](Adj_tok const &t)->bool{
			auto const  
				hit_f
				= [&t](int const o_row, int const o_col, int const c_row, int const c_col)->bool{
					return
						o_row != c_row
						&& (
							(t.row == o_row && t.col == o_col) || (t.row == c_row && t.col == c_col)
						)
					;
				}
			;

			return
				std::any_of(
					pairs.cbegin(), pairs.cend(),
					[&hit_f](Bk_pair const &p)->bool{
						return hit_f(p.o_row, p.o_col, p.c_row, p.c_col);
					}
				)
				|| std::any_of(
					angles.cbegin(), angles.cend(),
					[&hit_f](Angle_pair const &a)->bool{
						return hit_f(a.o_row, a.o_col, a.c_row, a.c_col);
					}
				)
			;
		}
	;

	auto const  
		eff_prio_f
		= [&ml_bracket_f](Adj_tok const &t)->Prio{
			return
				!Is_bracket_cls(t.cls) ? t.prio
				: ml_bracket_f(t) ? Prio::bracket
				: Prio::none
			;
		}
	;

	auto const  
		multiline_f
		= [&toks, &ml_bracket_f](int const i)->bool{
			return Is_bracket_cls(toks[i].cls) ? ml_bracket_f(toks[i]) : Breaks_around(toks, i);
		}
	;

	auto const  
		report_f
		= [&](int const owner, int const lo_row, int const hi_row){
			Prio const own = eff_prio_f(toks[owner]);

			int const  
				from
				= static_cast<int>(
					std::lower_bound(
						toks.cbegin(), toks.cend(), lo_row,
						[](Adj_tok const &t, int const row)->bool{ return t.row < row; }
					)
					- toks.cbegin()
				)
			;

			for(int j = from; j < n && toks[j].row <= hi_row; ++j){
				if(j == owner){
					continue;
				}

				if(
					Prio const p = eff_prio_f(toks[j]);
					p != Prio::none && p < own && !multiline_f(j) && !Shielded(shields, toks[j])
				){
					out.push_back(
						{
							toks[j].row, toks[j].col, "9.2",
							"'" + toks[j].text
							+ "': single-line token outranks the multi-line '"
							+ toks[owner].text + "' sharing its break-competition range",
							Fix_kind::none, 0, 0,
							toks[j].suspect || toks[owner].suspect
							? V_cat::suspect
							: V_cat::violation
						}
					);
				}
			}
		}
	;

	for(int i = 0; i < n; ++i){
		if( eff_prio_f(toks[i]) == Prio::none || !multiline_f(i) || Is_bracket_cls(toks[i].cls) ){
			continue;
		}

		if(toks[i].cls == Adj_cls::semi){
			report_f(i, toks[i].row, toks[i].row);

			continue;
		}

		if(i > 0 && toks[i - 1].row != toks[i].row){
			report_f(i, toks[i].row - 1, toks[i].row);
		}

		if(i + 1 < n && toks[i + 1].row != toks[i].row){
			report_f(i, toks[i].row, toks[i].row + 1);
		}
	}

	auto const  
		owner_f
		= [&toks, &report_f](int const o_row, int const o_col, int const c_row){
			auto const  
				it
				= std::find_if(
					toks.cbegin(), toks.cend(),
					[o_row, o_col](Adj_tok const &t)->bool{
						return t.row == o_row && t.col == o_col;
					}
				)
			;

			if(o_row != c_row && it != toks.cend()){
				int const i = static_cast<int>(it - toks.cbegin());

				report_f(i, o_row, o_row);
				report_f(i, c_row, c_row);
			}
		}
	;

	for(Bk_pair const &p : pairs){
		owner_f(p.o_row, p.o_col, p.c_row);
	}

	for(Angle_pair const &a : angles){
		owner_f(a.o_row, a.o_col, a.c_row);
	}
}

// §4.3 닫는 ')' 뒤의 개행이 단어로 이어지는 형태 — 그 개행의 발생원은 가상연산자 '▽' 뿐이다.
// ')' 가 다중행 괄호의 닫음이면 적법한 ▽ 개행이라 침묵하고(그 짝의 §9.4 는 별도 검사),
// 단일행 ')' 이면 ▽ 의 개행 경쟁(§9.2)으로 가른다 — ▽ 는 다중행 괄호보다 높고 이항 산술
// '/' 보다 낮으므로(§6.1 ◆), 두 행(')' 행·단어 행)에 그보다 높은 단일행 연산 토큰이 차폐면
// 밖에 서 있으면 그 개행은 성립할 수 없다.
//   · 경쟁자가 있으면 확정 위반 — 응집하거나 재배치해야 한다. (문장 매크로가 이 꼴을 겹쳐
//     쓰지만, 그 면제는 종전 분업대로 서브에이전트 몫이다.)
//   · 경쟁자가 없으면 적법한 ▽ 개행 — 침묵한다.
//   · 사이에 공행이 끼었거나 들여쓰기가 어긋난 형태(전개 변수선언 후보)는 표기만으로 못
//     가린다 — 종전대로 용의로 지목한다.
// 괄호류는 단일행이면 우선순위가 없고 다중행이면 ▽ 보다 낮으니(§6.2) 경쟁자가 아니다. 용의가
// 아닌 경쟁자를 만나면 거기서 멈추고, 용의만 있으면 마지막 용의를 들어 용의로 지목한다.
void sak::Check_word_paren_vop(
	Lines const &lines, Lines const &mask, std::vector<Adj_tok> const &toks,
	std::vector<Bk_pair> const &pairs, std::vector<Angle_pair> const &angles,
	std::vector<Violation> &out
){
	int const n = static_cast<int>(toks.size());
	std::vector<Shield> const shields = Build_shields(mask, toks, pairs, angles);

	for( int r = 0, rows = static_cast<int>(mask.size()); r < rows; ++r ){
		int const l = Last_significant_col(mask[r]);

		if(l < 0 || mask[r][l] != ')'){
			continue;
		}

		bool crossed = false;
		int const nr = Next_code_row_over_blanks(lines, mask, r, crossed);
		int const nc = nr < 0 ? -1 : First_significant_col(mask[nr]);

		if( nc < 0 || !is_word_char(mask[nr][nc]) ){
			continue;
		}

		if( int pr = r, pc = l; Match_bracket_back(mask, '(', ')', pr, pc) && pr != r ){
			continue;
		}

		if( crossed || Indent_depth(lines[nr]) != Indent_depth(lines[r]) ){
			out.push_back(
				{
					nr, nc, "4.3",
					crossed
					? "newline after single-line ')' before a word — blank lines do not license it"
					: "newline after single-line ')' before a word: cohere it,"
					" or it is a statement macro",
					Fix_kind::none, 0, 0, V_cat::suspect
				}
			);

			continue;
		}

		int hit = -1;
		bool solid = false;

		for(int j = 0; j < n && !solid; ++j){
			Adj_tok const &t = toks[j];

			if(
				(t.row == r || t.row == nr) && !Is_bracket_cls(t.cls) && t.prio < Prio::vop
				&& !Breaks_around(toks, j) && !Shielded(shields, t)
			){
				hit = j;
				solid = !t.suspect;
			}
		}

		if(hit >= 0){
			out.push_back(
				{
					nr, nc, "4.3",
					"newline after single-line ')' before a word: single-line '" + toks[hit].text
					+ "' outranks the virtual operator (9.2) — cohere it,"
					" or it is a statement macro",
					Fix_kind::none, 0, 0, solid ? V_cat::violation : V_cat::suspect
				}
			);
		}
	}
}

// 표현식 괄호(`(` `[` `[[`, 그리고 꺾쇠)의 안쪽 행들 — 문장이 아니라 괄호의 이음줄이다.
// 중괄호는 다르다: 그 안에는 문장이 살기 때문에 제외한다.
auto sak::Expr_inner_rows(
	int const rows, std::vector<Bk_pair> const &pairs, std::vector<Angle_pair> const &angles
)->std::vector<char>{
	std::vector<char> inner(rows, 0);

	auto const  
		mark_f
		= [&inner, rows](int const o_row, int const c_row){
			for(int r = o_row + 1; r < c_row && r < rows; ++r){
				inner[r] = 1;
			}
		}
	;

	for(Bk_pair const &p : pairs){
		if(p.kind != '{'){
			mark_f(p.o_row, p.c_row);
		}
	}

	for(Angle_pair const &a : angles){
		mark_f(a.o_row, a.c_row);
	}

	return inner;
}

// §9.4 잔여 — 다중행 기호형 토큰이 형성한 개행 경쟁 범위에 인접한 위·아래 행은 공행이어야 하고,
// 그 범위 안에는 공행이 있을 수 없다. 다중행 괄호 쪽은 Check_bracket_blank_line 이 맡으므로,
// 여기서는 괄호와 세미콜론을 뺀 나머지 토큰(곧 다중행 이항 연산자)이 만든 범위만 본다.
// 표현식 괄호의 안쪽 행들은 공행이 설 자리가 아니며, 그 괄호의 공행은 Check_bracket_blank_line 이
// 이미 본다.
void sak::Check_operator_blank_line(
	Lines const &lines, Lines const &mask, std::vector<Adj_tok> const &toks,
	std::vector<Bk_pair> const &pairs, std::vector<Violation> &out
){
	int const rows = static_cast<int>(lines.size());
	std::vector<char> const inner = Expr_inner_rows(rows, pairs, {});
	std::vector<char> in_range(rows, 0);

	for( int i = 0, n = static_cast<int>(toks.size()); i < n; ++i ){
		Adj_tok const &t = toks[i];

		if( t.prio == Prio::none || t.cls == Adj_cls::semi || Is_bracket_cls(t.cls) ){
			continue;
		}

		if(i > 0 && toks[i - 1].row != t.row){
			for(int r = toks[i - 1].row + 1; r < t.row; ++r){
				if( Is_blank_row(lines[r]) ){
					out.push_back({ r, 0, "9.4", "blank line inside a break-competition range" });
				}
			}

			in_range[ toks[i - 1].row ] = in_range[t.row] = 1;
		}

		if(i + 1 < n && toks[i + 1].row != t.row){
			in_range[t.row] = in_range[ toks[i + 1].row ] = 1;
		}
	}

	auto const  
		abuts_f
		= [&lines, &mask](int const nb, int const r)->bool{
			return
				!Is_blank_row(lines[nb]) && Has_code(mask[nb])
				&& Indent_depth(lines[nb]) == Indent_depth(lines[r])
			;
		}
	;

	for(int lo = 0; lo < rows; ++lo){
		if(in_range[lo] == 0){
			continue;
		}

		auto const end = std::find(in_range.cbegin() + lo, in_range.cend(), 0);
		int const hi = static_cast<int>(end - in_range.cbegin()) - 1;

		if(inner[lo] == 0 && inner[hi] == 0){
			if(
				lo > 0 && abuts_f(lo - 1, lo)
				&& ( Last_code_char(mask[lo - 1]) == ';' || Last_code_char(mask[lo - 1]) == '}' )
				&& !Continues_statement(mask[lo], false)
			){
				out.push_back({ lo, 0, "9.4", "missing blank line above multi-line operator" });
			}

			if(
				hi + 1 < rows && abuts_f(hi + 1, hi) && Last_code_char(mask[hi]) == ';'
				&& !Continues_statement(mask[hi + 1], true)
			){
				out.push_back({ hi, 0, "9.4", "missing blank line below multi-line operator" });
			}
		}

		lo = hi;
	}
}

// §3 단항 연산자 병기 — 첫 부호가 단항으로 판정되면 그 뒤에 같은 부호가 이어질 수 없다.
// 이중 부정은 `- -x` 가 아니라 `-(-x)` 다. 문맥 불변 자리는 Check_unary_juxtaposition 이 이미
// 보므로, 여기서는 판정이 있어야만 보이는 자리(앞이 키워드인 경우 등)를 마저 본다.
void sak::Check_unary_pair(std::vector<Adj_tok> const &toks, std::vector<Violation> &out){
	for( int i = 0, n = static_cast<int>(toks.size()); i + 1 < n; ++i ){
		if(
			Adj_tok const &t = toks[i];
			t.cls == Adj_cls::unidir && (t.text == "-" || t.text == "+")
			&& toks[i + 1].text == t.text && toks[i + 1].row == t.row
		){
			out.push_back({ t.row, t.col, "3", "unary operators need parentheses, not space" });
		}
	}
}

auto sak::is_declaration_modifier(std::string const &w)->bool{
	static char const * const  
		Modifiers[]
		= {
			"static", "inline", "virtual", "explicit", "friend", "extern", "mutable",
			"thread_local", "register", "typedef", "constexpr", "consteval", "constinit"
		}
	;

	return std::find( std::begin(Modifiers), std::end(Modifiers), w ) != std::end(Modifiers);
}

auto sak::is_typeless_declarator(std::vector<Adj_tok> const &toks, int const first)->bool{
	int const n = static_cast<int>(toks.size());

	for(int i = first; i < n; ++i){
		if(toks[i].text == "operator"){
			return true;
		}

		if(toks[i].text == "~"){
			++i;
		}

		if(
			i >= n || toks[i].cls != Adj_cls::word || is_basic_type(toks[i].text)
			|| is_declaration_modifier(toks[i].text) || toks[i].text == "decltype"
		){
			return false;
		}

		++i;

		if(i < n && toks[i].cls == Adj_cls::angle_open){
			for(int depth = 0; i < n; ++i){
				if(toks[i].cls == Adj_cls::angle_open){
					++depth;
				}
				else if(toks[i].cls == Adj_cls::angle_close && --depth == 0){
					++i;

					break;
				}
			}
		}

		if(i >= n || toks[i].text != "::"){
			return i < n && toks[i].text == "(";
		}
	}

	return false;
}

// §3 키워드 위치 — `const`·`volatile`·`constexpr` 은 언제나 수식할 대상의 **뒤**에 온다.
// 그러므로 이 키워드들의 왼쪽에는 반드시 수식받는 대상(타입 이름·`*`·닫는 괄호)이 있어야 한다.
// 왼쪽이 문장 경계이거나 `static`·`inline` 같은 앞쪽 한정자면, 그 키워드는 앞에 놓인 것이다.
void sak::Check_qualifier_prefix(
	std::vector<Adj_tok> const &toks, std::vector<Violation> &out
){
	for( int i = 0, n = static_cast<int>(toks.size()); i < n; ++i ){
		Adj_tok const &t = toks[i];

		if(
			t.cls != Adj_cls::word
			|| (t.text != "const" && t.text != "volatile" && t.text != "constexpr")
		){
			continue;
		}

		bool const  
			prefixed
			= i == 0 || toks[i - 1].cls == Adj_cls::semi || toks[i - 1].cls == Adj_cls::comma
			|| (toks[i - 1].cls == Adj_cls::open_b && toks[i - 1].text != "[")
			|| ( toks[i - 1].cls == Adj_cls::word && is_declaration_modifier(toks[i - 1].text) )
		;

		bool const typeless = t.text == "constexpr" && is_typeless_declarator(toks, i + 1);

		if(prefixed && !typeless){
			out.push_back(
				{
					t.row, t.col, "3",
					"'" + t.text + "' must follow what it qualifies, not precede it"
				}
			);
		}
	}
}

// §5.5 · §9.3 — 마커 없이 단어에서 단어로 넘어가는 개행.
//
// 행이 단어로 끝나고 다음 코드 행이 단어로 시작하는 자리는, 그 사이에 낫괄호가 열릴 때만
// 적법하다. 그런데 낫괄호가 열리는 자리는 모두 눈에 보인다 — `return`·`throw`·`using`·`case`
// 는 키워드고, 후행반환은 `->`, 인라인 타입은 `}`, 그리고 **변수 선언문은 2칸 마커**(§5.5,
// v2.2.0 부터 의무)다. 그러므로 키워드도 마커도 없는 단어↔단어 개행은 **어느 해석으로도
// 위반**이다 — 변수 선언이면 마커를 빠뜨린 것(§5.5)이고, 아니면 인접한 두 비기호형 토큰 사이에
// 개행을 둔 것(§9.3 — 발생원 목록 밖의 개행)이다. 어느 쪽이든 위반이므로 위양성 없이 확정한다.
// 두 행 사이의 순수 공행은 건너서 본다 — 공행은 발생원이 아니라 인가된 자리에 쌓인 형상(§9.4)
// 이므로, 공행을 끼워도 무허가 개행은 합법이 되지 않는다. 공행 판정은 raw 행으로 한다(컷마스크
// 에서는 주석 전용 행이 잘려 공백행처럼 보이기 때문). 2칸 마커는 주석을 걷어낸 행의 꼬리에
// 정확히 2칸이다.
void sak::Check_unmarked_wrap(
	Lines const &lines, Lines const &cut_lines, Lines const &cut_mask,
	std::vector<Violation> &out
){
	static char const * const  
		Openers[]
		= { "return", "throw", "using", "case", "co_return", "co_yield", "else", "do", "try" }
	;

	for( int r = 0, rows = static_cast<int>(cut_mask.size()); r < rows; ++r ){
		std::string const &a = cut_mask[r];

		if( !Has_code(a) ){
			continue;
		}

		bool crossed = false;
		int const nr = Next_code_row_over_blanks(lines, cut_mask, r, crossed);

		if(nr < 0){
			continue;
		}

		std::string const &b = cut_mask[nr];
		int const a_end = Last_significant_col(a), b_beg = First_significant_col(b);

		if(
			a_end < 0 || b_beg < 0 || !is_word_char(a[a_end]) || !is_word_char(b[b_beg])
			|| std::isdigit( static_cast<unsigned char>(b[b_beg]) )
			|| std::find( std::begin(Openers), std::end(Openers), Word_ending_at(a, a_end) )
			!= std::end(Openers)
			|| Tail_spaces(cut_lines[r]) == 2
		){
			continue;
		}

		out.push_back(
			{
				r, a_end, "5.5",
				std::string(
					"word wraps to word without the two-space marker: a variable declaration is"
					" missing its marker (5.5), or two adjacent tokens are split by a newline (9.3)"
				)
				+ (crossed ? " — blank lines do not license the split" : "")
			}
		);
	}
}

// §5.5 — 이름이 타입에 붙은 채 `=` 로 이어지는 다중행 변수 선언.
//
// M1(Check_unmarked_wrap)은 타입 행 다음이 **단어**로 시작하는 자리를 본다. 그 형제가 여기다 —
// 타입과 이름이 한 행에 붙어 있고 다음 행이 **`=`** 로 시작하는 자리. 변수 선언문의 낫괄호가
// 다중행이므로 타입 표현이 끝나는 행에 2칸 마커가 있어야 하고 이름은 한 단계 깊게 내려가야
// 하는데(§5.5), 그 둘을 한 행에 붙여 두면 마커가 설 자리조차 없다.
//
// **선언인지 어떻게 아는가.** 대입문의 좌변은 하나의 표현식이라 **피연산자가 둘 나란히 설 수
// 없다.** 그러므로 `=` 앞 행의 마지막 토큰이 단어이고 그 앞이 (같은 행의) 단어·닫는 꺾쇠·앞에
// 단어를 둔 데코레이터라면, 그 행은 무언가를 선언한 것이다.
//
//   result / obj.field / arr[i] / *p     → 표현식 (앞이 없거나 양방향 연산자·괄호)
//   int x / vector<int> v / Foo *p / ns::Type v3  → 선언 (앞이 단어·닫는 꺾쇠·데코레이터)
//
// 빼는 자리 셋: ① 함수 기본설정·삭제·순수가상(`auto f() const` `= default;`) — 마지막 단어 앞이
// 닫는 괄호라 술어가 저절로 비켜간다. ② 템플릿 기본 인자·함수 기본 매개변수 — 표현식 괄호(꺾쇠
// 포함) 안이라 걸러진다. ③ C++20 `concept` — 규약이 아직 다루지 않는다. 데코레이터가 끼어 있으면
// (`Foo *p`) 그 앞까지 본다 — 앞이 없으면 역참조다(`*p = y`). 2칸 마커가 있으면 그 행은 타입 표현이
// 끝나는 행이라 여기 걸릴 일이 없다.
void sak::Check_glued_declarator(
	Lines const &cut_lines, std::vector<Adj_tok> const &toks,
	std::vector<Bk_pair> const &pairs, std::vector<Angle_pair> const &angles,
	std::vector<Violation> &out
){
	int const rows = static_cast<int>(cut_lines.size());
	std::vector<char> const inner = Expr_inner_rows(rows, pairs, angles);

	auto const  
		typed_f
		= [&toks](int const k)->bool{
			return toks[k].cls == Adj_cls::word || toks[k].cls == Adj_cls::angle_close;
		}
	;

	for( int i = 2, n = static_cast<int>(toks.size()); i < n; ++i ){
		Adj_tok const &eq = toks[i], &name = toks[i - 1], &lead = toks[i - 2];
		int const r = name.row;

		bool const  
			decl
			= ( typed_f(i - 2) && lead.text != "concept" )
			|| (
				lead.cls == Adj_cls::unidir
				&& (lead.text == "*" || lead.text == "&" || lead.text == "&&")
				&& i >= 3 && toks[i - 3].row == r && typed_f(i - 3)
			)
		;

		if(
			eq.cls == Adj_cls::bidir && eq.text == "=" && r == eq.row - 1
			&& r >= 0 && r < rows && inner[r] == 0
			&& name.cls == Adj_cls::word && lead.row == r && decl
			&& cut_lines[r].size() >= 2 && Tail_spaces(cut_lines[r]) != 2
		){
			out.push_back(
				{
					name.row, name.col, "5.5",
					"multi-line variable declaration: the declarator is glued to its type."
					" Put the type alone on its line with the two-space marker, the declarator"
					" one level deeper, and the closing ';' on its own line"
				}
			);
		}
	}
}

// 감싸는 `{` 쌍이 문장·선언의 스코프(함수·제어문·람다 본체, namespace, 클래스 본체, extern
// 링키지 블록)인지 — 그 안의 행들은 괄호의 이음줄이 아니라 문장들이라, 인접 문자열 리터럴의
// 개행을 면허하는 "다중행 괄호 안"이 아니다. 판정이 서지 않는 여는 자리(중괄호 초기화 `Foo{`,
// `]`·`>` 뒤 등)는 false 로 두어 보수적으로 면허한다(위양성 0 우선 — 거짓 음성 수용).
// 파일 첫머리의 나체 블록과 `)` 뒤(함수·제어문·람다 본체)는 스코프다. `=`·`,`·`(`·`>`·`:`·`]` 등
// 뒤는 초기화·표현식 문맥으로 보수 분류한다.
auto sak::Brace_opens_statement_scope(Lines const &mask, Bk_pair const &p)->bool{
	if( int r = p.o_row, c = p.o_col - 1; !Prev_significant(mask, r, c) || mask[r][c] == ')' ){
		return true;
	}
	else if( !is_word_char(mask[r][c]) ){
		return false;
	}
	else{
		std::string const w = Word_ending_at(mask[r], c);

		auto const  
			tag_f
			= [](std::string const &x)->bool{
				return
					x == "struct" || x == "class" || x == "union" || x == "enum"
					|| x == "namespace"
				;
			}
		;

		return
			tag_f(w) || w == "do" || w == "else" || w == "try" || w == "extern"
			|| tag_f(  Word_before( mask, r, c - static_cast<int>(w.size()) + 1 )  )
		;
	}
}

// §9.1 인접 문자열 리터럴 — 두 리터럴 사이의 개행은 다중행 괄호 안에서만 허용된다.
// 토큰 스트림에서 연속한 두 일반 문자열 리터럴이 정확히 한 행 차이로 이어질 때, 이 자리를
// 엄격히 포함하는 표현 괄호(`(`·`[`·`[[`·꺾쇠·초기화류 `{`)가 하나도 없으면 위반. 문장 스코프의
// `{`(Brace_opens_statement_scope)는 면허가 아니다. 낫괄호(『)는 pairs 에 없으므로, 문장
// 머리까지 거슬러 올라(최대 400 토큰) 그 흔적 — 여는 키워드(return 등)·변수 선언문의 2칸 마커 —
// 이 보이면 보수적으로 침묵한다. 원시 문자열·문자 리터럴·사이에 주석·공행이 낀 자리도
// 침묵(sak_coverage). 접합 자리의 우선순위는 Prio::str_adj(§6.1 ◆) — §9.2 경쟁 통합은 커버리지 밖.
void sak::Check_string_splice_newline(
	Lines const &mask, Lines const &cut_lines, Seg_lines const &segs,
	std::vector<Adj_tok> const &toks, std::vector<Bk_pair> const &pairs,
	std::vector<Angle_pair> const &angles, std::vector<Violation> &out
){
	int const seg_rows = static_cast<int>(segs.size());

	auto const  
		plain_string_f
		= [&segs, seg_rows](int const row, int const col)->bool{
			if(row >= seg_rows){
				return false;
			}

			auto const  
				s
				= std::find_if(
					segs[row].cbegin(), segs[row].cend(),
					[col](Segment const &x)->bool{ return x.col == col; }
				)
			;

			return s != segs[row].cend() && s->kind == Seg_kind::string_lit;
		}
	;

	auto const  
		comment_f
		= [&segs, seg_rows](int const row, int const col, bool const after)->bool{
			return
				row < seg_rows
				&& std::any_of(
					segs[row].cbegin(), segs[row].cend(),
					[col, after](Segment const &s)->bool{
						return s.kind == Seg_kind::comment && (after ? s.col > col : s.col < col);
					}
				)
			;
		}
	;

	for( int i = 0, n = static_cast<int>(toks.size()); i + 1 < n; ++i ){
		Adj_tok const &a = toks[i], &b = toks[i + 1];

		auto const  
			encloses_f
			= [&a, &b](int const o_row, int const o_col, int const c_row, int const c_col)->bool{
				return
					std::tie(o_row, o_col) < std::tie(a.row, a.col)
					&& std::make_tuple(c_row, c_col) > std::make_tuple(b.row, b.col + b.len - 1)
				;
			}
		;

		if(
			a.cls != Adj_cls::lit || b.cls != Adj_cls::lit || b.row != a.row + 1
			|| !plain_string_f(a.row, a.col) || !plain_string_f(b.row, b.col)
			|| comment_f(a.row, a.col, true) || comment_f(b.row, b.col, false)
		){
			continue;
		}

		bool const  
			licensed
			= std::any_of(
				pairs.cbegin(), pairs.cend(),
				[&](Bk_pair const &p)->bool{
					return
						encloses_f(p.o_row, p.o_col, p.c_row, p.c_col)
						&& ( p.kind != '{' || !Brace_opens_statement_scope(mask, p) )
					;
				}
			)
			|| std::any_of(
				angles.cbegin(), angles.cend(),
				[&encloses_f](Angle_pair const &g)->bool{
					return encloses_f(g.o_row, g.o_col, g.c_row, g.c_col);
				}
			)
		;

		if(licensed){
			continue;
		}

		bool virtual_trace = false;
		int stmt_lo = a.row;

		for(int j = i - 1; j >= 0 && i - j < 400 && !virtual_trace; --j){
			Adj_tok const &t = toks[j];

			if(
				t.cls == Adj_cls::semi
				|| (
					(t.cls == Adj_cls::open_b || t.cls == Adj_cls::close_b)
					&& (t.text == "{" || t.text == "}")
				)
			){
				break;
			}

			stmt_lo = t.row;

			virtual_trace
			= t.cls == Adj_cls::word
			&& (
				t.text == "return" || t.text == "throw" || t.text == "using"
				|| t.text == "case" || t.text == "co_return" || t.text == "co_yield"
			);
		}

		for(int r = stmt_lo; !virtual_trace && r <= a.row; ++r){
			virtual_trace
			= r >= 0 && r < static_cast<int>(cut_lines.size()) && Tail_spaces(cut_lines[r]) == 2;
		}

		if(!virtual_trace){
			out.push_back(
				{
					b.row, b.col, "9.1",
					"adjacent string literals: the newline between them is allowed only"
					" inside a multi-line bracket — wrap them in parentheses"
				}
			);
		}
	}
}

// §9.3 — `}` 로 끝난 행 다음 코드 행이 `(`·`[` 로 시작하는 자리. IIFE 의 호출 괄호가 절단된
// 것이면 위반(부착 자리 — §4.2 틈 조건)이고, 괄호문(`(*fp)();`)·람다문 같은 새 문장의 머리면
// 적법하다. 렉서 수준에서는 갈리지 않아 용의로만 지목한다(속성 `[[` 는 제외 — 적법한 머리).
void sak::Check_brace_paren_newline(
	Lines const &lines, Lines const &mask, std::vector<Violation> &out
){
	for( int r = 0, rows = static_cast<int>(mask.size()); r < rows; ++r ){
		int const l = Last_significant_col(mask[r]);

		if(l < 0 || mask[r][l] != '}'){
			continue;
		}

		bool crossed = false;
		int const nr = Next_code_row_over_blanks(lines, mask, r, crossed);
		int const nc = nr < 0 ? -1 : First_significant_col(mask[nr]);

		if(
			nc < 0 || (mask[nr][nc] != '(' && mask[nr][nc] != '[')
			|| mask[nr].compare(nc, 2, "[[") == 0
		){
			continue;
		}

		out.push_back(
			{
				nr, nc, "9.3",
				std::string("newline between '}' and '") + mask[nr][nc]
				+ "': a call attachment (IIFE) or a new statement? notation cannot settle this",
				Fix_kind::none, 0, 0, V_cat::suspect
			}
		);
	}
}

// 충돌 사각 — 확정 위반이 아니라 용의로 지목해 사람의 판정에 넘긴다.
void sak::Check_suspects(std::vector<Adj_tok> const &toks, std::vector<Violation> &out){
	for(Adj_tok const &t : toks){
		if(t.suspect){
			out.push_back(
				{
					t.row, t.col, "8.4",
					"'" + t.text + "': notation cannot settle this — declaration or operator?",
					Fix_kind::none, 0, 0, V_cat::suspect
				}
			);
		}
	}
}
