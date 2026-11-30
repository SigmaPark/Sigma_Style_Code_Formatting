/*  SPDX-FileCopyrightText: (c) 2020 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include "check_internal.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sak{
	// 콜론 낫괄호의 두 갈래 — 상속·enum 기반 타입 지정이냐, 생성자 멤버초기화 리스트냐.
	enum class Colon_vb_kind{ inherit_or_enum, ctor_init };

	static auto Next_code_row(Lines const &lines, Lines const &mask, int const from)->int;
	static auto Is_scope_colon(std::string const &m, int const c)->bool;

	template<class HIT>
	static auto Seek_depth0(Lines const &mask, int const last, int &row, int &col, HIT const &hit)
	->bool;

	static auto Find_stmt_semi(Lines const &mask, int &row, int &col)->bool;

	static void Push_anchor_indent_check(
		Lines const &lines, Lines const &mask, int const cur_row, char const *msg,
		std::vector<Violation> &out
	);

	static auto Colon_body_open(Lines const &mask, Colon_vb_kind const kind, int &row, int &col)
	->bool;

	static void Check_colon_cbracket_layout(
		Lines const &lines, Lines const &mask,
		int const a_row, int const a_col, Colon_vb_kind const kind,
		std::vector<Violation> &out
	);

	static auto Type_decl_colon(Lines const &mask, int &row, int &col)->bool;

	static void Scan_type_decl_colon(
		Lines const &lines, Lines const &mask, std::vector<Violation> &out
	);

	static auto Is_ctor_init_colon(Lines const &mask, int const r, int const c)->bool;

	static void Scan_ctor_init_colon(
		Lines const &lines, Lines const &mask, std::vector<Violation> &out
	);

	static auto Marker_decl_semi(Lines const &mask, int const r, int &row, int &col)->bool;
	static auto Marker_decl_close_row(Lines const &mask, int const r)->int;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// from 다음의 코드 행(공행과 주석·전처리 등 무코드 행은 건너뜀)의 번호. 없으면 행 수(rows).
auto sak::Next_code_row(Lines const &lines, Lines const &mask, int const from)->int{
	int nr = from + 1;

	for(
		int const rows = static_cast<int>(lines.size());
		nr < rows && ( Is_blank_row(lines[nr]) || !Has_code(mask[nr]) );
		++nr
	){}

	return nr;
}

// m[c] 의 ':' 가 범위해결 `::` 의 한 쪽인가.
auto sak::Is_scope_colon(std::string const &m, int const c)->bool{
	return( c + 1 < static_cast<int>(m.size()) && m[c + 1] == ':' ) || (c > 0 && m[c - 1] == ':');
}

// (row,col) 부터 last 행까지 ()[]{} 통합 깊이를 세며, 깊이 0 에서 hit(행, 열) 이 참인 첫 자리로
// 옮긴다. 찾으면 true.
template<class HIT>
auto sak::Seek_depth0(Lines const &mask, int const last, int &row, int &col, HIT const &hit)
->bool{
	for(int depth = 0; row <= last; ++row, col = 0){
		for( std::string const &m = mask[row]; col < static_cast<int>(m.size()); ++col ){
			if( depth == 0 && hit(m, col) ){
				return true;
			}

			if(m[col] == '(' || m[col] == '[' || m[col] == '{'){
				++depth;
			}
			else if(m[col] == ')' || m[col] == ']' || m[col] == '}'){
				--depth;
			}
		}
	}

	return false;
}

// (row,col) 부터 행을 넘어가며 깊이 0 의 짝 `;` 를 찾아 그 자리로 옮긴다. 찾으면 true.
auto sak::Find_stmt_semi(Lines const &mask, int &row, int &col)->bool{
	auto const semi_f = [](std::string const &m, int const i)->bool{ return m[i] == ';'; };

	return Seek_depth0( mask, static_cast<int>(mask.size()) - 1, row, col, semi_f );
}

// 다음 코드 행을 찾고, 그 들여쓰기 ≥ cur+1 이 아니면 §5.5 위반(msg)으로 기록.
void sak::Push_anchor_indent_check(
	Lines const &lines, Lines const &mask, int const cur_row, char const *msg,
	std::vector<Violation> &out
){
	int const nr = Next_code_row(lines, mask, cur_row), cur = Indent_depth(lines[cur_row]);

	if( nr < static_cast<int>(lines.size()) && Indent_depth(lines[nr]) < cur + 1 ){
		Push_fix(out, { nr, 0, "5.5", msg }, Fix_kind::indent, 0, cur + 1);
	}
}

// §5.5 낫괄호 — return/throw/using 앵커 (같은 구조: 여는 키워드 ~ 닫는 ';').
// 세 조건 검사: (a) 여는 키워드가 행 마지막 코드 토큰인지, (b) 짝 ';' 가 그 행 첫 코드
// 토큰인지, (c) 다음 코드 행 들여쓰기 ≥ cur+1 (내용 +1). 세 키워드는 정본 §5.5 표에서
// 동일 구조(open=keyword, close=';')이므로 단일 매처로 통합. 그 외 앵커(`->`·`case`·
// 변수선언·`:`)는 의미적 판정이 더 필요해 별도. 같은 행에서 ';' 를 찾으면 단일행이라 낫괄호가
// 발현하지 않는다. 다음 행 들여쓰기는 키워드가 행 마지막일 때에만 본다 — 키워드 뒤에 표현식이
// 이어지면 "다음 코드 행"이 낫괄호 내용의 첫 행이 아니라 중간 괄호의 닫는 행일 수 있다.
void sak::Check_anchor_keyword_semicolon(
	Lines const &lines, Lines const &mask, std::vector<Violation> &out
){
	for( int r = 0, rows = static_cast<int>(lines.size()); r < rows; ++r ){
		std::string const &m = mask[r];

		for( int c = 0, n = static_cast<int>(m.size()); c < n; ){
			if( !Word_starts_at(m, c) ){
				++c;

				continue;
			}

			std::string const w = Word_at(m, c);

			c += static_cast<int>(w.size());

			int sr = r, sc = c;

			if(w != "return" && w != "throw" && w != "using"){
				continue;
			}

			bool const closed = Find_stmt_semi(mask, sr, sc);

			if(closed && sr == r){
				continue;
			}

			auto const tail = std::find_if(m.cbegin() + c, m.cend(), Is_code_char);

			if(tail != m.cend()){
				out.push_back(
					{
						r, static_cast<int>(tail - m.cbegin()), "5.5",
						"return/throw/using: keyword not last"
					}
				);
			}

			if(closed){
				std::string const &sm = mask[sr];

				if(
					auto const head = std::find_if(sm.cbegin(), sm.cbegin() + sc, Is_code_char);
					head != sm.cbegin() + sc
				){
					out.push_back(
						{
							sr, static_cast<int>(head - sm.cbegin()), "5.5",
							"return/throw/using: ';' not first"
						}
					);
				}
			}

			if(tail == m.cend()){
				Push_anchor_indent_check(
					lines, mask, r, "corner bracket: continuation underindented", out
				);
			}
		}
	}
}

// §5.5 후행반환 `->` 낫괄호.
// `->` 직전(행을 거슬러서)의 의미 토큰이 `)` 이면 후행반환 자리로 본다. 같은 행에 `{` 또는 `;` 가
// (괄호 깊이 0) 없으면 다중행 낫괄호 발현 — 다음 코드 행 들여쓰기 ≥ `->` 행 +1.
void sak::Check_anchor_trailing_return(
	Lines const &lines, Lines const &mask, std::vector<Violation> &out
){
	auto const  
		ends_f
		= [](std::string const &m, int const i)->bool{ return m[i] == '{' || m[i] == ';'; }
	;

	for( int r = 0, rows = static_cast<int>(lines.size()); r < rows; ++r ){
		std::string const &m = mask[r];

		for( int c = 0, n = static_cast<int>(m.size()); c + 1 < n; ++c ){
			int pr = r, pc = c - 1, sr = r, sc = c + 2;

			if(
				m.compare(c, 2, "->") == 0
				&& Prev_significant(mask, pr, pc) && mask[pr][pc] == ')'
				&& !Seek_depth0(mask, r, sr, sc, ends_f)
			){
				Push_anchor_indent_check(
					lines, mask, r, "corner bracket: continuation underindented", out
				);
			}
		}
	}
}

// `}` 의 짝 `{` 직전(혹은 그 직전 식별자 직전)이 struct/class/union/enum 인지 확인.
// `new struct S{ 1 }` 는 정의가 아니라 상술형 타입 지정 + 중괄호 초기화라 제외한다.
auto sak::Is_inline_type_close(Lines const &mask, Bk_pair const &p)->bool{
	if(p.kind != '{'){
		return false;
	}

	std::string const &m = mask[p.o_row];

	auto const  
		code_before_f
		= [&m](int const col)->int{
			return col <= 0 ? -1 : static_cast<int>( m.find_last_not_of(" \t@", col - 1) );
		}
	;

	auto const  
		is_tag_f
		= [](std::string const &w)->bool{
			return w == "struct" || w == "class" || w == "union" || w == "enum";
		}
	;

	auto const  
		not_new_f
		= [&mask, &p](std::string const &w, int const end)->bool{
			return Word_before( mask, p.o_row, end - static_cast<int>(w.size()) + 1 ) != "new";
		}
	;

	int const q = code_before_f(p.o_col);
	std::string const w = q < 0 ? "" : Word_ending_at(m, q);

	if( is_tag_f(w) ){
		return not_new_f(w, q);
	}

	int const q2 = code_before_f( q - static_cast<int>(w.size()) + 1 );
	std::string const w2 = q2 < 0 ? "" : Word_ending_at(m, q2);

	return is_tag_f(w2) && not_new_f(w2, q2);
}

// §5.5 인라인 타입 정의 낫괄호 — `struct{…}『var…』;` 패턴.
// 매처 결과의 `{ }` 짝 중 인라인 타입 정의의 close 인 것을 골라, close `}` 가 행 마지막이고
// 다음 코드 행이 선언자 머리(식별자·`*`·`&`·매몰 선언자 `(`)로 시작하면 다중행 낫괄호 발현 —
// 다음 코드 행 들여쓰기 ≥ `}` 행 +1.
// 이 자리는 sak 이 마커 없이도 구조를 확정하므로, v2.10 의무 2칸 마커의 누락·오개수(≠2)까지
// 위양성 0 으로 잡아 자동삽입한다(일반 변수선언 자리와 달리). `}` 가 행의 진짜 마지막 글자
// (주석·문자열 꼬리 없음)일 때 꼬리 잉여가 정확히 2칸인지 강제하고, 다른 개수(0·1·3·탭 혼입)는
// gap_right 로 2칸 정규화한다.
void sak::Check_anchor_inline_type(
	Lines const &lines, Lines const &mask,
	std::vector<Bk_pair> const &pairs, std::vector<Violation> &out
){
	for(Bk_pair const &p : pairs){
		if( !Is_inline_type_close(mask, p) ){
			continue;
		}

		std::string const &m = mask[p.c_row];
		int const end = p.c_col + p.c_len;

		if( std::any_of(m.cbegin() + end, m.cend(), Is_code_char) ){
			continue;
		}

		int const nr = Next_code_row(lines, mask, p.c_row);

		if( nr >= static_cast<int>(lines.size()) ){
			continue;
		}

		if(
			char const head = mask[nr][ First_significant_col(mask[nr]) ];
			!is_word_char(head) && head != '*' && head != '&' && head != '('
		){
			continue;
		}

		if( m.find('@', end) == std::string::npos && lines[p.c_row].substr(end) != "  " ){
			Push_fix(
				out, { p.c_row, end, "5.5", "inline type: var-decl marker must be two spaces" },
				Fix_kind::gap_right, end, 2
			);
		}

		Push_anchor_indent_check(
			lines, mask, p.c_row, "inline type: var-list underindented", out
		);
	}
}

// §5.5 case 라벨 낫괄호.
// `case` 단어 같은 행에 (괄호 깊이 0, `::` 제외) `:` 없으면 다중행 발현 —
// 다음 코드 행 들여쓰기 ≥ `case` 행 +1.
void sak::Check_anchor_case(
	Lines const &lines, Lines const &mask, std::vector<Violation> &out
){
	auto const  
		label_f
		= [](std::string const &m, int const i)->bool{
			return m[i] == ':' && !Is_scope_colon(m, i);
		}
	;

	for( int r = 0, rows = static_cast<int>(lines.size()); r < rows; ++r ){
		std::string const &m = mask[r];

		for( int c = 0, n = static_cast<int>(m.size()); c < n; ){
			if( !Word_starts_at(m, c) ){
				++c;

				continue;
			}

			std::string const w = Word_at(m, c);

			c += static_cast<int>(w.size());

			if( int sr = r, sc = c; w == "case" && !Seek_depth0(mask, r, sr, sc, label_f) ){
				Push_anchor_indent_check(
					lines, mask, r, "corner bracket: continuation underindented", out
				);
			}
		}
	}
}

// 콜론 앵커 다음 (row,col) 부터 짝지어질 body '{' 를 전방 스캔으로 찾아 그 자리로 옮긴다.
// 표현식 안(()·[]·<> 깊이 > 0)의 중괄호는 braced-init 이라 대상이 아니고, 깊이 0 의 ';' 를 먼저
// 만나면 멈춘다. ctor init 자리에선 'mem_{val}' 형태의 braced-init 를 body '{' 로 오인하지 않도록,
// '{' 직전 코드 문자가 식별자면 braced-init 로 간주해 짝 '}' 까지 건너뛴다.
auto sak::Colon_body_open(Lines const &mask, Colon_vb_kind const kind, int &row, int &col)
->bool{
	int paren = 0, square = 0, angle = 0, curly = 0;

	auto const  
		body_f
		= [&mask, kind, &row, &col]()->bool{
			int pr = row, pc = col - 1;

			return
				kind != Colon_vb_kind::ctor_init
				|| !( Prev_significant(mask, pr, pc) && is_word_char(mask[pr][pc]) )
			;
		}
	;

	for( int const rows = static_cast<int>(mask.size()); row < rows; ++row, col = 0 ){
		for( std::string const &m = mask[row]; col < static_cast<int>(m.size()); ++col ){
			char const ch = m[col];
			bool const in_expr = paren > 0 || square > 0 || angle > 0;

			if(ch == '(' || ch == ')'){
				paren += ch == '(' ? 1 : -1;
			}
			else if(ch == '[' || ch == ']'){
				square += ch == '[' ? 1 : -1;
			}
			else if(ch == '<'){
				++angle;
			}
			else if(ch == '>' && angle > 0){
				--angle;
			}
			else if(ch == '{' && !in_expr){
				if(curly == 0 && body_f()){
					return true;
				}

				++curly;
			}
			else if(ch == '}' && !in_expr && curly > 0){
				--curly;
			}
			else if(ch == ';' && paren == 0 && square == 0 && angle == 0 && curly == 0){
				return false;
			}
		}
	}

	return false;
}

// §5.5 콜론 낫괄호 — 상속·enum 기반 타입·생성자 init list 세 자리 공통 레이아웃 검사.
// 앵커 ':' 위치를 받아, 짝지어질 body '{' 를 찾고, 다중행이면 세 조건 검사:
//   (a) ':' 이 여는 행 마지막 코드 토큰인지
//   (b) '{' 이 닫는 행 첫 코드 토큰인지
//   (c) 사이 첫 코드 행 들여쓰기 ≥ ind(':') + 1 — (a) 가 성립할 때만
void sak::Check_colon_cbracket_layout(
	Lines const &lines, Lines const &mask,
	int const a_row, int const a_col, Colon_vb_kind const kind,
	std::vector<Violation> &out
){
	int br = a_row, bc = a_col + 1;

	if( !Colon_body_open(mask, kind, br, bc) || br == a_row ){
		return;
	}

	std::string const &am = mask[a_row], &bm = mask[br];

	auto const  
		tail = std::find_if(am.cbegin() + a_col + 1, am.cend(), Is_code_char),
		head = std::find_if(bm.cbegin(), bm.cbegin() + bc, Is_code_char)
	;

	if(tail != am.cend()){
		out.push_back(
			{ a_row, static_cast<int>(tail - am.cbegin()), "5.5", "colon cbracket: ':' not last" }
		);
	}

	if(head != bm.cbegin() + bc){
		out.push_back(
			{ br, static_cast<int>(head - bm.cbegin()), "5.5", "colon cbracket: '{' not first" }
		);
	}

	int const nr = Next_code_row(lines, mask, a_row), cur = Indent_depth(lines[a_row]);

	if( tail == am.cend() && nr < br && Indent_depth(lines[nr]) < cur + 1 ){
		Push_fix(
			out, { nr, 0, "5.5", "colon cbracket: content underindented" },
			Fix_kind::indent, 0, cur + 1
		);
	}
}

// 타입 선언 키워드 다음 (row,col) 부터 ()·[]·<> 깊이 0 의 콜론(`::` 제외)을 찾아 그 자리로
// 옮긴다. 앞서 '{' 나 ';' 을 만나면 본체 시작 또는 전방 선언이라 false.
auto sak::Type_decl_colon(Lines const &mask, int &row, int &col)->bool{
	int paren = 0, square = 0, angle = 0;

	for( int const rows = static_cast<int>(mask.size()); row < rows; ++row, col = 0 ){
		for( std::string const &m = mask[row]; col < static_cast<int>(m.size()); ++col ){
			char const ch = m[col];

			if(ch == '(' || ch == ')'){
				paren += ch == '(' ? 1 : -1;
			}
			else if(ch == '[' || ch == ']'){
				square += ch == '[' ? 1 : -1;
			}
			else if(ch == '<'){
				++angle;
			}
			else if(ch == '>' && angle > 0){
				--angle;
			}
			else if(paren == 0 && square == 0 && angle == 0){
				if(ch == ';' || ch == '{'){
					return false;
				}

				if( ch == ':' && !Is_scope_colon(m, col) ){
					return true;
				}
			}
		}
	}

	return false;
}

// §5.5 콜론 낫괄호 스캐너 (A) — 상속·enum 기반 타입.
// class/struct/union/enum 키워드 앵커에서 전방 스캔해 depth-0 ':' 이 나오면 앵커 확정.
// 'enum class Name' / 'enum struct Name' 의 class/struct 는 건너뛴다(enum 이 앵커).
void sak::Scan_type_decl_colon(
	Lines const &lines, Lines const &mask, std::vector<Violation> &out
){
	for( int r = 0, rows = static_cast<int>(lines.size()); r < rows; ++r ){
		std::string const &m = mask[r];

		for( int c = 0, n = static_cast<int>(m.size()); c < n; ){
			if( !Word_starts_at(m, c) ){
				++c;

				continue;
			}

			std::string const w = Word_at(m, c);
			int const q = c == 0 ? -1 : static_cast<int>( m.find_last_not_of(" \t@", c - 1) );

			bool const  
				anchor
				= w == "union" || w == "enum"
								|| (
									(w == "class" || w == "struct")
									&& ( q < 0 || Word_ending_at(m, q) != "enum" )
								)
			;

			c += static_cast<int>(w.size());

			if( int cr = r, cc = c; anchor && Type_decl_colon(mask, cr, cc) ){
				Check_colon_cbracket_layout(
					lines, mask, cr, cc, Colon_vb_kind::inherit_or_enum, out
				);
			}
		}
	}
}

// (r,c) 의 ':' 가 생성자 멤버초기화 리스트의 콜론인가 — 범위해결이 아니고, 좌측 근접 코드
// 문자(행을 거슬러서)가 ')' 이며, 문장 시작부터 여기까지 삼항 '?' 가 모두 짝지어져 있다.
// 문장 시작 = 역방향으로 ()·[] 깊이 0 의 ';' / '{' / '}' 를 만난 바로 뒤 (또는 파일 시작).
auto sak::Is_ctor_init_colon(Lines const &mask, int const r, int const c)->bool{
	if(
		int pr = r, pc = c - 1;
		Is_scope_colon(mask[r], c) || !Prev_significant(mask, pr, pc) || mask[pr][pc] != ')'
	){
		return false;
	}

	auto const  
		[start_row, start_col]
		= [&mask, r, c]()->std::pair<int, int>{
			int paren = 0, square = 0;

			for(int lr = r, lc = c - 1; lr >= 0;){
				if(lc < 0){
					if(--lr >= 0){
						lc = static_cast<int>(mask[lr].size()) - 1;
					}

					continue;
				}

				char const ch = mask[lr][lc];

				if(ch == ')' || ch == '('){
					paren += ch == ')' ? 1 : -1;
				}
				else if(ch == ']' || ch == '['){
					square += ch == ']' ? 1 : -1;
				}
				else if( paren == 0 && square == 0 && (ch == ';' || ch == '{' || ch == '}') ){
					return{ lr, lc + 1 };
				}

				if(paren < 0 || square < 0){
					return{ -1, -1 };
				}

				--lc;
			}

			return{ 0, 0 };
		}()
	;

	if(start_row < 0){
		return false;
	}

	int questions = 0;

	for(int rr = start_row, paren = 0, square = 0; rr <= r; ++rr){
		std::string const &sm = mask[rr];
		int const end = rr == r ? c : static_cast<int>(sm.size());

		for(int cc = rr == start_row ? start_col : 0; cc < end; ++cc){
			char const ch = sm[cc];

			if(ch == '(' || ch == ')'){
				paren += ch == '(' ? 1 : -1;
			}
			else if(ch == '[' || ch == ']'){
				square += ch == '[' ? 1 : -1;
			}
			else if(paren == 0 && square == 0){
				if(ch == '?'){
					++questions;
				}
				else if( ch == ':' && !Is_scope_colon(sm, cc) && questions > 0 ){
					--questions;
				}
			}
		}
	}

	return questions == 0;
}

// §5.5 콜론 낫괄호 스캐너 (B) — 생성자 멤버초기화 리스트.
void sak::Scan_ctor_init_colon(
	Lines const &lines, Lines const &mask, std::vector<Violation> &out
){
	for( int r = 0, rows = static_cast<int>(lines.size()); r < rows; ++r ){
		for( int c = 0, n = static_cast<int>(mask[r].size()); c < n; ++c ){
			if( mask[r][c] == ':' && Is_ctor_init_colon(mask, r, c) ){
				Check_colon_cbracket_layout(lines, mask, r, c, Colon_vb_kind::ctor_init, out);
			}
		}
	}
}

// §5.5 콜론 낫괄호 — 두 스캐너 병치 진입점.
void sak::Check_anchor_colon_cbracket(
	Lines const &lines, Lines const &mask, std::vector<Violation> &out
){
	Scan_type_decl_colon(lines, mask, out);
	Scan_ctor_init_colon(lines, mask, out);
}

// §5.5 변수 선언문 낫괄호 — 의무화된 2칸 마커로 반자동 감지 (v2.10: 마커는 권장이 아니라
// 의무). 마지막 top-notorious(vexing parse)라 파서 없이는 잡기 어려운 자리를, 사용자가 놓은
// "타입 끝·개행 직전 잉여공백 2칸"(§5.5)을 신뢰하고 닫는 `;` 로 재검증해 잡는다. 마커 자체의
// 누락은 (인라인 타입 자리를 뺀) 일반 변수선언에선 sak 이 구조를 확정 못 해 감지 불가 —
// 서브에이전트가 채운다. sak 은 마커가 있을 때 그 레이아웃만 검증한다.
// 판정: 어떤 행이 (마스크 기준) 정확히 공백 2칸으로 끝나고, 그 앞 마지막 코드 문자가 타입
// 표현의 꼬리로 볼 수 있으면(‹`; { } ) ] , ( [`› 아님) 여는 낫괄호 후보. 후보부터 통합
// 깊이 추적으로 depth-0 `;`(중첩 `()[]{}`·람다 본문 skip)을 다른 행에서 찾으면 변수선언
// 낫괄호로 확정하고 그 `;` 자리로 (row,col) 을 옮긴다. 미확정이면 조용히 넘긴다(무해한
// 거짓음성 → 서브에이전트 폴백). 위양성 0 계약은 사용자 표식을 신뢰하는 형태로 지킨다.
auto sak::Marker_decl_semi(Lines const &mask, int const r, int &row, int &col)->bool{
	std::string const &m = mask[r];
	int const t = static_cast<int>(m.size()) - 2;

	if(
		Tail_spaces(m) != 2 || t <= 0 || !Is_code_char(m[t - 1])
		|| std::string_view(";{})],([").find(m[t - 1]) != std::string_view::npos
	){
		return false;
	}

	row = r;
	col = t;

	return Find_stmt_semi(mask, row, col) && row > r;
}

// 변수 선언문 2칸 마커 행인가 — 확정된 짝 `;` 가 닫는 행의 첫 코드 토큰이면 그 행을, 아니면 -1.
auto sak::Marker_decl_close_row(Lines const &mask, int const r)->int{
	int sr = r, sc = 0;

	return Marker_decl_semi(mask, r, sr, sc) && First_significant_col(mask[sr]) == sc ? sr : -1;
}

// §9.4 — 다중행 낫괄호(§5.5)도 다중행 괄호와 같은 공행 봉투를 요구한다(§5 서두 — 가상
// 괄호도 괄호류). 렉서가 원문에서 확정할 수 있는 자리만 본다(위양성 0 원칙).
//   · 여는 행(위쪽) — return/throw/using 이 행 끝에 홀로 선 행(『 가 행 끝에서 열린다),
//     그리고 변수 선언문의 2칸 마커 행. 위 인접 행이 같은 깊이의 문장 종결(`;`·`}`)이면
//     그 사이엔 공행이 필수다.
//   · 닫는 행(아래쪽) — 전개된 낫괄호의 종결 `;` 홀로 행(직전 코드 행이 한 단계 깊은
//     전개 내용일 때만 — 홀로 선 빈 문장 `;` 과 가른다). 아래 인접 행이 같은 깊이의 코드면
//     그 사이엔 공행이 필수다.
// 다중행 소괄호·첨자·속성 안은 문장이 아니라 이음줄이라 제외한다(`for` 머리의 `;` 포함).
void sak::Check_cbracket_blank_line(
	Lines const &lines, Lines const &mask, Lines const &cut_mask,
	std::vector<Bk_pair> const &pairs, std::vector<Violation> &out
){
	int const rows = static_cast<int>(lines.size());

	std::vector<char> const  
		inner
		= [&pairs, rows]()->std::vector<char>{
			std::vector<char> in(rows, 0);

			for(Bk_pair const &p : pairs){
				for(int r = p.o_row + 1; p.kind != '{' && r < p.c_row && r < rows; ++r){
					in[r] = 1;
				}
			}

			return in;
		}()
	;

	auto const  
		abuts_f
		= [&lines, &mask](int const nb, int const r)->bool{
			return
				!Is_blank_row(lines[nb]) && Has_code(mask[nb])
				&& Indent_depth(lines[nb]) == Indent_depth(lines[r])
			;
		}
	;

	for(int r = 0; r < rows; ++r){
		int const fc = First_significant_col(mask[r]);

		if(inner[r] != 0 || fc < 0){
			continue;
		}

		int const lc = Last_significant_col(mask[r]);
		std::string const w = Word_at(mask[r], fc);

		bool const  
			open_row
			= (
				(w == "return" || w == "throw" || w == "using")
				&& lc == fc + static_cast<int>(w.size()) - 1
			)
			|| Marker_decl_close_row(cut_mask, r) >= 0
		;

		if(
			open_row && r > 0 && abuts_f(r - 1, r)
			&& ( Last_code_char(mask[r - 1]) == ';' || Last_code_char(mask[r - 1]) == '}' )
		){
			out.push_back({ r, 0, "9.4", "missing blank line above multi-line corner bracket" });
		}

		if(
			mask[r][fc] == ';' && lc == fc && r > 0 && r + 1 < rows
			&& Has_code(mask[r - 1]) && Indent_depth(lines[r - 1]) == Indent_depth(lines[r]) + 1
			&& abuts_f(r + 1, r) && !Continues_statement(mask[r + 1], true)
		){
			out.push_back({ r, 0, "9.4", "missing blank line below multi-line corner bracket" });
		}
	}
}

// §5.5 변수 선언문 마커 레이아웃 — (b) `;` 이 닫는 행 첫 코드 토큰, (c) 이음줄 들여쓰기 ≥ 마커
// 행 +1. (a) 타입이 마커 행 마지막인 것은 마커가 보장하므로 생략한다.
void sak::Check_anchor_var_decl_marker(
	Lines const &lines, Lines const &mask, std::vector<Violation> &out
){
	for( int r = 0, rows = static_cast<int>(lines.size()); r < rows; ++r ){
		if( int sr = r, sc = 0; Marker_decl_semi(mask, r, sr, sc) ){
			std::string const &sm = mask[sr];

			if(
				auto const head = std::find_if(sm.cbegin(), sm.cbegin() + sc, Is_code_char);
				head != sm.cbegin() + sc
			){
				out.push_back(
					{
						sr, static_cast<int>(head - sm.cbegin()), "5.5",
						"var-decl marker: ';' not first"
					}
				);
			}

			Push_anchor_indent_check(
				lines, mask, r, "var-decl marker: continuation underindented", out
			);
		}
	}
}
