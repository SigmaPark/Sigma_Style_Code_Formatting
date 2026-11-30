/*  SPDX-FileCopyrightText: (c) 2020 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include "check_internal.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <numeric>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace sak{
	static auto Angle_list_open(Lines const &mask, bool const tmpl, int &row, int &col)->bool;
	static void Skip_past_bracket(Lines const &mask, int &row, int &col);
	static auto Angles_opened_at(Lines const &mask, int row, int col)->std::vector<Angle_pair>;
	static auto Is_closer_signal(Lines const &mask, int const row, int const col)->bool;
	static auto Is_anchored_closer(Lines const &mask, int const row, int const col)->bool;
	static auto Angles_closed_at(Lines const &mask, int row, int col)->std::vector<Angle_pair>;

	static auto Glued_declarator_tail(
		std::string const &m, int const from, bool const decor_head
	)->bool;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// §9.4 — 다중행 꺾쇠도 다중행 괄호와 같은 공행 봉투를 요구한다(§5 서두 — 꺾쇠도 괄호류).
void sak::Check_angle_blank_line(
	Lines const &lines, Lines const &mask, Angle_pair const &a, std::vector<Violation> &out
){
	Check_close_open_blank_line(lines, mask, a.o_row, a.c_row, a.c_col, 1, '<', out);
}

// Angle_pair 벡터를 위치 기준으로 정렬해 완전히 동일한 중복 쌍을 제거한다(여러 매처의
// 결과를 병합할 때·중첩 template 안 static_cast 가 두 번 잡히는 자리를 정리).
void sak::Dedup_angles(std::vector<Angle_pair> &v){
	auto const  
		key_f
		= [](Angle_pair const &a)->std::tuple<int const &, int const &, int const &, int const &>{
			return std::tie(a.o_row, a.o_col, a.c_row, a.c_col);
		}
	;

	std::sort(
		v.begin(), v.end(),
		[&key_f](Angle_pair const &a, Angle_pair const &b)->bool{ return key_f(a) < key_f(b); }
	);

	v.erase(
		std::unique(
			v.begin(), v.end(),
			[&key_f](Angle_pair const &a, Angle_pair const &b)->bool{ return key_f(a) == key_f(b); }
		),
		v.end()
	);
}

// 앵커 뒤에서 꺾쇠 목록을 여는 첫 `<` 를 찾는다. `template` 은 식별자·`::`·개행을 건너뛸 수
// 있고(`obj.template get<T>()`, `template class Foo<T>;`), `*_cast` 는 같은 행의 공백만 건넌다.
// `<=` `<<` `<=>` 와 빈 `<>`(§5.1)는 목록을 열지 않는다.
auto sak::Angle_list_open(Lines const &mask, bool const tmpl, int &row, int &col)->bool{
	auto const  
		lists_f
		= [&mask, &row, &col]()->bool{
			std::string const &m = mask[row];

			return
				m[col] == '<'
				&& (
					col + 1 >= static_cast<int>(m.size())
					|| std::string_view("=<>").find(m[col + 1]) == std::string_view::npos
				)
			;
		}
	;

	if(!tmpl){
		std::size_t const p = mask[row].find_first_not_of(" \t@", col);

		col = static_cast<int>(p);

		return p != std::string::npos && lists_f();
	}

	for( int const last = static_cast<int>(mask.size()) - 1; Next_code(mask, last, row, col); ){
		std::string const &m = mask[row];

		if(m[col] == '<'){
			return lists_f();
		}

		if( is_word_char(m[col]) ){
			col
			= static_cast<int>(
				std::find_if_not(m.cbegin() + col, m.cend(), is_word_char) - m.cbegin()
			);
		}
		else if( m.compare(col, 2, "::") == 0 ){
			col += 2;
		}
		else{
			return false;
		}
	}

	return false;
}

// (row,col) 의 `(` 또는 `[` 에서 짝 닫는 괄호 바로 뒤로 옮긴다. 짝이 없으면 row 가 행 수에 닿는다.
void sak::Skip_past_bracket(Lines const &mask, int &row, int &col){
	char const open = mask[row][col], close = open == '(' ? ')' : ']';

	for( int depth = 0, rows = static_cast<int>(mask.size()); row < rows; ++row, col = 0 ){
		for( std::string const &m = mask[row]; col < static_cast<int>(m.size()); ++col ){
			if(m[col] == open){
				++depth;
			}
			else if(m[col] == close && --depth == 0){
				++col;

				return;
			}
		}
	}
}

// (row,col) 의 여는 `<` 부터 짝 `>` 를 depth 추적으로 찾아 쌍들을 낸다. `>>` 는 두 개의 닫힘으로
// 분해한다. `(...)` `[...]` 내부는 통째로 건너뛴다(내부 표현식의 나체 `<`/`>` 는 안전). 문장 경계
// (`;`·`{`)나 파일 끝에 닿으면 빈 결과.
auto sak::Angles_opened_at(Lines const &mask, int row, int col)->std::vector<Angle_pair>{
	struct Pos{ int r, c; };

	std::vector<Pos> opens(1, { row, col });
	std::vector<Angle_pair> out;

	auto const  
		close_f
		= [&opens, &out, &row](int const c){
			out.push_back({ opens.back().r, opens.back().c, row, c });
			opens.pop_back();
		}
	;

	for(++col; !opens.empty();){
		if( row >= static_cast<int>(mask.size()) ){
			return{};
		}

		std::string const &m = mask[row];

		if( col >= static_cast<int>(m.size()) ){
			++row;
			col = 0;

			continue;
		}

		if(m[col] == '(' || m[col] == '['){
			Skip_past_bracket(mask, row, col);

			continue;
		}

		if( m.compare(col, 3, "<=>") == 0 ){
			col += 3;
		}
		else if( m.compare(col, 2, "<=") == 0 || m.compare(col, 2, "<<") == 0 ){
			col += 2;
		}
		else if( m.compare(col, 2, ">=") == 0 ){
			close_f(col);
			col += 2;
		}
		else if( m.compare(col, 2, ">>") == 0 ){
			if(opens.size() < 2){
				return{};
			}

			close_f(col);
			close_f(col + 1);
			col += 2;
		}
		else if(m[col] == '<'){
			opens.push_back({ row, col++ });
		}
		else if(m[col] == '>'){
			close_f(col++);
		}
		else if(m[col] == ';' || m[col] == '{'){
			return{};
		}
		else{
			++col;
		}
	}

	return out;
}

// template/static_cast/dynamic_cast/const_cast/reinterpret_cast 뒤 `<` 부터 짝 `>` 를 찾는다.
auto sak::Match_template_cast_angles(Lines const &mask)->std::vector<Angle_pair>{
	std::vector<Angle_pair> out;

	for( int r = 0, rows = static_cast<int>(mask.size()); r < rows; ++r ){
		std::string const &m = mask[r];

		for( int c = 0, n = static_cast<int>(m.size()); c < n; ){
			if( !Word_starts_at(m, c) ){
				++c;

				continue;
			}

			std::string const w = Word_at(m, c);
			bool const tmpl = w == "template";

			c += static_cast<int>(w.size());

			bool const  
				cast
				= w == "static_cast" || w == "dynamic_cast"
				|| w == "const_cast" || w == "reinterpret_cast"
			;

			if( int o_r = r, o_c = c; (tmpl || cast) && Angle_list_open(mask, tmpl, o_r, o_c) ){
				std::vector<Angle_pair> const a = Angles_opened_at(mask, o_r, o_c);

				out.insert(out.end(), a.cbegin(), a.cend());
			}
		}
	}

	Dedup_angles(out);

	return out;
}

// `>` 뒤 첫 의미 토큰이 "표현식을 시작할 수 없는 토큰"(닫힘 신호)인지 판정한다. 이런
// 자리의 `>` 는 이항 비교/시프트일 수 없어 닫는 꺾쇠로 확정된다((col) 은 그 토큰의 시작).
// 1문자 신호는 구조 토큰과 단항형 없는 연산자, 2문자 신호는 둘째 문자로 단항형·`::`·리터럴·
// fold 를 갈라내며, 키워드 신호는 정확한 단어 경계로 본다.
auto sak::Is_closer_signal(Lines const &mask, int const row, int const col)->bool{
	std::string const &m = mask[row];
	char const c0 = m[col], c1 = col + 1 < static_cast<int>(m.size()) ? m[col + 1] : '\0';
	std::string const w = Word_starts_at(m, col) ? Word_at(m, col) : "";

	return
		std::string_view("{;,)]}?/%|^=").find(c0) != std::string_view::npos
		|| (c0 == ':' && c1 != ':') || (c0 == '&' && c1 == '&') || (c0 == '!' && c1 == '=')
		|| ( (c0 == '+' || c0 == '*') && c1 == '=' ) || ( c0 == '-' && (c1 == '=' || c1 == '>') )
		|| (  c0 == '.' && c1 != '.' && !std::isdigit( static_cast<unsigned char>(c1) )  )
		|| w == "const" || w == "constexpr" || w == "volatile" || w == "static"
	;
}

// (row,col) 의 `>` 가 닫힘 신호에 앵커된 닫는 꺾쇠 후보인가 — `>=`·`>>` 런 중간, `->`·`<=>`
// 조각, `operator>`·`operator>>` 이름은 후보가 아니다.
auto sak::Is_anchored_closer(Lines const &mask, int const row, int const col)->bool{
	std::string const &m = mask[row];

	int const  
		run = static_cast<int>( m.find_last_not_of('>', col) + 1 ),
		last = static_cast<int>(mask.size()) - 1
	;

	int r = row, c = col + 1;

	return
		m[col] == '>' && m[col + 1] != '=' && m[col + 1] != '>'
		&& ( col == 0 || (m[col - 1] != '-' && m[col - 1] != '=') )
		&& Word_before(mask, row, run) != "operator"
		&& Next_code(mask, last, r, c) && Is_closer_signal(mask, r, c)
	;
}

// 닫는 꺾쇠 후보 `>` 에서 역방향으로 짝 `<` 를 찾아 쌍(중첩 포함)을 낸다. 짝 없는 여는 괄호·
// 문장 경계·나체 `<<` 에 닿으면 빈 결과.
auto sak::Angles_closed_at(Lines const &mask, int row, int col)->std::vector<Angle_pair>{
	struct Pos{ int r, c; };

	std::vector<Pos> closes(1, { row, col });
	std::vector<Angle_pair> out;

	for(--col; !closes.empty(); --col){
		if(col < 0){
			if(--row < 0){
				return{};
			}

			col = static_cast<int>(mask[row].size());

			continue;
		}

		std::string const &m = mask[row];
		char const ch = m[col];

		if(ch == ')' || ch == ']'){
			if( !Match_bracket_back(mask, ch == ')' ? '(' : '[', ch, row, col) ){
				return{};
			}
		}
		else if( std::string_view("([{};").find(ch) != std::string_view::npos ){
			return{};
		}
		else if( ch == '>' && col >= 2 && m.compare(col - 2, 2, "<=") == 0 ){
			col -= 2;
		}
		else if(ch == '>' && col > 0 && m[col - 1] == '-'){
			--col;
		}
		else if(ch == '>'){
			closes.push_back({ row, col });
		}
		else if( ch == '<' && Word_before(mask, row, col) != "operator" ){
			if(col > 0 && m[col - 1] == '<'){
				return{};
			}

			out.push_back({ row, col, closes.back().r, closes.back().c });
			closes.pop_back();
		}
	}

	return out;
}

// 닫힘 신호로 앵커되는 꺾쇠 — `template`/`*_cast` 앵커의 보완재로, 인스턴스화·상속·후행반환·
// brace-init·특수화·변수 템플릿을 커버.
auto sak::Match_closer_anchored_angles(Lines const &mask)->std::vector<Angle_pair>{
	std::vector<Angle_pair> out;

	for( int r = 0, rows = static_cast<int>(mask.size()); r < rows; ++r ){
		for( int c = 0, n = static_cast<int>(mask[r].size()); c < n; ++c ){
			if( Is_anchored_closer(mask, r, c) ){
				std::vector<Angle_pair> const a = Angles_closed_at(mask, r, c);

				out.insert(out.end(), a.cbegin(), a.cend());
			}
		}
	}

	Dedup_angles(out);

	return out;
}

// §5.4 다중행 꺾쇠 레이아웃 — 여는 `<` 이 여는 행 마지막·닫는 `>` 이 닫는 행 첫·여닫는
// 들여쓰기 동일·중간 코드 행 들여쓰기 ≥ 여는 행 +1.
// `>>` 로 분해된 둘째 `>` 의 pair 는 첫 `>` 뒤라 닫는 행 첫 토큰 검사가 첫 pair 에 맡긴다.
void sak::Check_multiline_angle(
	Lines const &lines, Lines const &mask, Angle_pair const &p, std::vector<Violation> &out
){
	if(p.o_row == p.c_row){
		return;
	}

	int const o_ind = Indent_depth(lines[p.o_row]);

	if( o_ind != Indent_depth(lines[p.c_row]) ){
		Push_fix(
			out, { p.c_row, 0, "5.4", "angle: open/close indent differ" },
			Fix_kind::indent, 0, o_ind
		);
	}

	std::string const &o_line = mask[p.o_row], &c_line = mask[p.c_row];

	auto const  
		open_tail = std::find_if(o_line.cbegin() + p.o_col + 1, o_line.cend(), Is_code_char),
		close = c_line.cbegin() + p.c_col,
		close_head = std::find_if(c_line.cbegin(), close, Is_code_char)
	;

	if(open_tail != o_line.cend()){
		out.push_back(
			{
				p.o_row, static_cast<int>(open_tail - o_line.cbegin()), "5.4",
				"angle: opening '<' not last token"
			}
		);
	}

	if( close_head != close && !(close_head + 1 == close && *close_head == '>') ){
		out.push_back(
			{
				p.c_row, static_cast<int>(close_head - c_line.cbegin()), "5.4",
				"angle: closing '>' not first token"
			}
		);
	}

	for(int r = p.o_row + 1; r < p.c_row; ++r){
		if( !lines[r].empty() && Has_code(mask[r]) && Indent_depth(lines[r]) < o_ind + 1 ){
			Push_fix(
				out, { r, 0, "5.4", "angle: middle line indent insufficient" },
				Fix_kind::indent, 0, o_ind + 1
			);
		}
	}
}

// §4.3 — 다중행 닫는 `>` 뒤에 피연산 토큰(단어)이 이어지면 `▽` 가 개행하므로 `>` 가 행 끝에
// 남아야 한다(위반). 부착·종결 토큰(`(`·`::`·`;`·`>>` 의 짝 `>` 등)은 `▽` 자리가 아니라 침묵.
void sak::Check_angle_close_last(
	Lines const &mask, Angle_pair const &p, std::vector<Violation> &out
){
	if(p.o_row == p.c_row){
		return;
	}

	std::string const &c_line = mask[p.c_row];
	auto const it = std::find_if(c_line.cbegin() + p.c_col + 1, c_line.cend(), Is_code_char);

	if( it != c_line.cend() && is_word_char(*it) ){
		out.push_back(
			{
				p.c_row, static_cast<int>(it - c_line.cbegin()), "4.3",
				"'>' before an operand: it must end the line"
			}
		);
	}
}

// 다중행 꺾쇠의 닫는 `>` 뒤로 이어지는 `::식별자(::식별자)*` 타입 사슬의 끝(마지막 식별자
// 바로 뒤) 열을 돌려준다. 사슬 꼴이 아니면 -1.
auto sak::Angle_chain_end(std::string const &m, int const from)->int{
	int i = from;

	while( m.compare(i, 2, "::") == 0 ){
		auto const  
			word = m.cbegin() + i + 2,
			end = std::find_if_not(word, m.cend(), is_word_char)
		;

		if(end == word){
			return -1;
		}

		i = static_cast<int>(end - m.cbegin());
	}

	return i == from ? -1 : i;
}

// P5 약식 꼬리 — 타입이 끝난 지점 뒤가 `<공백> 식별자 (;|,|=)` 꼴(선언자를 타입 닫는 행에
// 붙인 약식)인지 본다. 그 밖(호출 `(`·부착 `{`·표현식 `==` 등)은 거짓(위양성 0).
// decor_head 는 식별자 앞의 데코레이터 `*`·`&` 허용 여부 — 인라인 타입의 `}` 는 피연산자가
// 될 수 없어 곱셈·비트 AND 와 모호하지 않으므로 중괄호 쪽만 허용한다(꺾쇠 사슬 끝은 값일 수
// 있어 불허).
auto sak::Glued_declarator_tail(
	std::string const &m, int const from, bool const decor_head
)->bool{
	std::size_t const  
		lead = m.find_first_not_of(" \t", from),
		name = decor_head ? m.find_first_not_of("*&", lead) : lead
	;

	if(
		lead == static_cast<std::size_t>(from) || name == std::string::npos
		|| !is_word_char(m[name])
	){
		return false;
	}

	std::size_t const  
		tail
		= m.find_first_not_of(
			" \t", std::find_if_not(m.cbegin() + name, m.cend(), is_word_char) - m.cbegin()
		)
	;

	return
		tail != std::string::npos
		&& std::string_view(";,=").find(m[tail]) != std::string_view::npos
	;
}

// §5.5 P5 — 다중행 타입의 변수 선언은 낫괄호를 전개해야 한다. 다중행 `<...>` 의 닫는 행이
// `>::사슬 <공백> 식별자 (;|,|=)` 꼴이면 위반. 좁게 — 사슬과 약식 꼬리가 정확히 맞는 자리만
// 본다(위양성 0).
void sak::Check_declarator_expansion(
	Lines const &mask, Angle_pair const &p, std::vector<Violation> &out
){
	if(p.o_row == p.c_row){
		return;
	}

	if(
		int const i = Angle_chain_end(mask[p.c_row], p.c_col + 1);
		i >= 0 && Glued_declarator_tail(mask[p.c_row], i, false)
	){
		out.push_back(
			{ p.c_row, p.c_col, "5.5", "multi-line declaration must expand its corner bracket" }
		);
	}
}

// §5.5 P5 — 인라인 타입 정의도 동일하다. 다중행 `{...}` 로 타입을 정의한 변수 선언문의 닫는
// 행이 `} <공백> 식별자 (;|,|=)` 꼴이면 위반. 선언자가 하나든 여럿이든 같다.
void sak::Check_declarator_expansion_brace(
	Lines const &mask, std::vector<Bk_pair> const &pairs, std::vector<Violation> &out
){
	for(Bk_pair const &p : pairs){
		if(
			p.o_row != p.c_row && Is_inline_type_close(mask, p)
			&& Glued_declarator_tail(mask[p.c_row], p.c_col + p.c_len, true)
		){
			out.push_back(
				{ p.c_row, p.c_col, "5.5", "multi-line declaration must expand its corner bracket" }
			);
		}
	}
}

// §8.4 경계 공백 — 여는 `<` 직전 word 는 무공백, 닫는 `>` 직후 word 는 공백·`(` `[` 은 무공백.
void sak::Check_angle_boundary(
	Lines const &mask, Angle_pair const &p, std::vector<Violation> &out
){
	std::string const &o_line = mask[p.o_row], &c_line = mask[p.c_row];

	if(
		std::size_t const q = o_line.find_last_not_of(" \t", p.o_col - 1);
		q != std::string::npos && q + 1 < static_cast<std::size_t>(p.o_col)
		&& is_word_char(o_line[q])
	){
		Push_fix(
			out, { p.o_row, p.o_col, "8.4", "angle: space between word and '<'" },
			Fix_kind::gap_left, p.o_col, 0
		);
	}

	std::size_t const q = c_line.find_first_not_of(" \t", p.c_col + 1);

	if(q == std::string::npos){
		return;
	}

	bool const has_space = q > static_cast<std::size_t>(p.c_col + 1);

	if( (c_line[q] == '(' || c_line[q] == '[') && has_space ){
		Push_fix(
			out, { p.c_row, p.c_col + 1, "8.4", "angle: space between '>' and '(' or '['" },
			Fix_kind::gap_right, p.c_col + 1, 0
		);
	}
	else if( is_word_char(c_line[q]) && !has_space ){
		Push_fix(
			out, { p.c_row, p.c_col + 1, "8.4", "angle: '>' and word need one space" },
			Fix_kind::gap_right, p.c_col + 1, 1
		);
	}
}

// §8.5 안쪽 공백 n — 단일행 꺾쇠는 자기 안에 든 단일행 꺾쇠의 최대 중첩 단계 +1.
void sak::Check_angle_inner_space(
	Lines const &mask, std::vector<Angle_pair> const &pairs,
	Angle_pair const &p, std::vector<Violation> &out
){
	if(p.o_row != p.c_row){
		return;
	}

	auto const  
		depth_f
		= [&pairs](Angle_pair const &a, auto const &self)->int{
			return
				std::accumulate(
					pairs.cbegin(), pairs.cend(), 0,
					[&a, &self](int const d, Angle_pair const &b)->int{
						bool const  
							inside
							= b.o_row == b.c_row
							&& std::tie(b.o_row, b.o_col) > std::tie(a.o_row, a.o_col)
							&& std::tie(b.c_row, b.c_col) < std::tie(a.c_row, a.c_col)
						;

						return inside ? std::max( d, self(b, self) + 1 ) : d;
					}
				)
			;
		}
	;

	int const n = depth_f(p, depth_f);
	std::string const &m = mask[p.o_row];

	int const  
		left = static_cast<int>( m.find_first_not_of(" \t", p.o_col + 1) ) - (p.o_col + 1),
		right = p.c_col - 1 - static_cast<int>( m.find_last_not_of(" \t", p.c_col - 1) )
	;

	if(left != n){
		Push_fix(
			out, { p.o_row, p.o_col + 1, "8.5", "angle: inner space must be N" },
			Fix_kind::gap_right, p.o_col + 1, n
		);
	}

	if(right != n){
		Push_fix(
			out, { p.o_row, p.c_col - right, "8.5", "angle: inner space must be N" },
			Fix_kind::gap_left, p.c_col, n
		);
	}
}
