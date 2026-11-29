/*  SPDX-FileCopyrightText: (c) 2020 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include "check_internal.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

namespace sak{
	struct Edit_op;

	static auto is_ws(char const c)->bool;
	static auto Strip_ws(std::string const &line)->std::string;

	static auto Is_signal_gap(
		std::vector<Adj_tok> const &toks, int const row, int const col, Fix_kind const kind
	)->bool;

	static auto Gap_width(std::string const &line, int const col, Fix_kind const kind)->int;
	static void Apply_edit_op(std::string &line, Edit_op const &op);

	static auto Fixable(
		Lines const &lines, int const lo, int const hi, bool const final_newline
	)->std::vector<Violation>;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// edit 한 항목: 어느 행·열의 위반을 어떤 수정으로 처리했는지.
struct sak::Edit_op{
	int row, col, val;
	Fix_kind kind;
};
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

auto sak::is_ws(char const c)->bool{
	return c == ' ' || c == '\t';
}

// 한 행에서 공백·탭을 모두 뺀 문자열 — 회귀 게이트용(비공백·줄 구조 불변 증명).
auto sak::Strip_ws(std::string const &line)->std::string{
	std::string out;

	std::remove_copy_if( line.cbegin(), line.cend(), std::back_inserter(out), is_ws );

	return out;
}

// 그 경계의 공백이 표기 판정에 참여하는 신호인가 — 문맥 의존 글리프의 좌우 경계에 붙은 공백 런.
auto sak::Is_signal_gap(
	std::vector<Adj_tok> const &toks, int const row, int const col, Fix_kind const kind
)->bool{
	return
		std::any_of(
			toks.cbegin(), toks.cend(),
			[row, col, kind](Adj_tok const &t)->bool{
				return
					t.row == row && t.lex == Tk_cls::skip && t.cls != Adj_cls::lit
					&& (
						(kind == Fix_kind::gap_left && col == t.col)
						|| (kind == Fix_kind::gap_right && col == t.col + t.len)
					)
				;
			}
		)
	;
}

// 그 경계에 지금 놓인 공백·탭의 폭.
auto sak::Gap_width(std::string const &line, int const col, Fix_kind const kind)->int{
	if(kind == Fix_kind::gap_left){
		auto const from = line.crend() - col;

		return static_cast<int>( std::find_if_not(from, line.crend(), is_ws) - from );
	}

	auto const from = line.cbegin() + col;

	return static_cast<int>( std::find_if_not(from, line.cend(), is_ws) - from );
}

// 한 행에 수정을 적용한다. gap 은 fix_col 경계의 공백·탭 런을 val 개의 공백으로,
// indent 는 선두 공백·탭 구역을 val 개의 탭으로 맞춘다(모두 공백·탭만 건드린다).
void sak::Apply_edit_op(std::string &line, Edit_op const &op){
	if(op.kind == Fix_kind::indent){
		line.replace(
			line.cbegin(), std::find_if_not(line.cbegin(), line.cend(), is_ws), op.val, '\t'
		);
	}
	else if(op.kind == Fix_kind::gap_left){
		line.replace(
			std::find_if_not(line.crend() - op.col, line.crend(), is_ws).base(),
			line.cbegin() + op.col, op.val, ' '
		);
	}
	else if(op.kind == Fix_kind::gap_right){
		auto const from = line.cbegin() + op.col;

		line.replace( from, std::find_if_not(from, line.cend(), is_ws), op.val, ' ' );
	}
}

auto sak::Fixable(
	Lines const &lines, int const lo, int const hi, bool const final_newline
)->std::vector<Violation>{
	Seg_lines const segs = scan_lines(lines);

	// 신호 공백 불가침 — 판정에 참여하는 공백의 유무를 자동교정이 뒤집어선 안 된다.
	std::vector<Adj_tok> const  
		toks
		= [mask = render_mask(lines, segs), &segs]()->std::vector<Adj_tok>{
			std::vector<Adj_tok> t = Tokenize_file(mask, segs);
			Adjudicate_tokens(t);

			return t;
		}()
	;

	std::vector<Violation> out;

	for( Violation const &v : check_lines(lines, segs, final_newline) ){
		// 용의는 확정 판정이 아니므로 자동교정 대상이 아니다 — 손대지 않는다.
		if(
			v.cat != V_cat::violation || v.fix == Fix_kind::none
			|| v.row < lo || v.row > hi
		){
			continue;
		}

		// 폭만 다듬는 교정은 허용하되, 신호(있음/없음)를 뒤집는 교정은 손대지 않는다.
		if(
			(v.fix == Fix_kind::gap_left || v.fix == Fix_kind::gap_right)
			&& Is_signal_gap(toks, v.row, v.fix_col, v.fix)
			&& ( Gap_width(lines[v.row], v.fix_col, v.fix) == 0 ) != (v.fix_val == 0)
		){
			continue;
		}

		out.push_back(v);
	}

	return out;
}

auto sak::edit_lines(
	Lines const &input, int const lo, int const hi, bool const final_newline
)->Edit_result{
	Lines lines = input;
	std::vector<Edit_note> fixed_notes;

	// 고정점까지 반복 — 매 패스 재검사해 자동교정 힌트(fix != none)를 모아 적용한다.
	for(int pass = 0; pass < 8; ++pass){
		std::vector<Violation> const fixes = Fixable(lines, lo, hi, final_newline);

		if(fixes.empty()){
			break;
		}

		for(Violation const &v : fixes){
			fixed_notes.push_back({ v.row, v.col, v.rule, v.message, true, v.cat });
		}

		// 한 행 안에서는 오른쪽(높은 열)부터 적용해 앞선 수정이 뒤 열을 밀지 않게 한다.
		// indent 는 fix_col 이 0 이라 자연히 마지막에 적용된다.
		std::vector<Edit_op> const  
			ops
			= [&fixes]()->std::vector<Edit_op>{
				std::vector<Edit_op> o;
				o.reserve(fixes.size());

				for(Violation const &v : fixes){
					o.push_back({ v.row, v.fix_col, v.fix_val, v.fix });
				}

				std::sort(
					o.begin(), o.end(),
					[](Edit_op const &a, Edit_op const &b)->bool{
						return a.row != b.row ? a.row < b.row : a.col > b.col;
					}
				);

				return o;
			}()
		;

		for(Edit_op const &op : ops){
			Apply_edit_op(lines[op.row], op);
		}
	}

	// 회귀 게이트 — 공백·탭 제거 후 바이트 동일 + 행 수 불변이어야 자동교정이 정당하다.
	bool const  
		ok
		= lines.size() == input.size()
		&& std::equal(
			lines.cbegin(), lines.cend(), input.cbegin(),
			[](std::string const &a, std::string const &b)->bool{
				return Strip_ws(a) == Strip_ws(b);
			}
		)
	;

	Lines const &settled = ok ? lines : input;

	return
		{
			settled,
			[&]()->std::vector<Edit_note>{
				std::vector<Edit_note> notes;

				// 자동교정 기록(중복 제거) — 게이트를 통과했을 때만 유효하다.
				if(ok){
					for(Edit_note const &fn : fixed_notes){
						auto const  
							same_f
							= [&fn](Edit_note const &seen)->bool{
								return
									seen.row == fn.row && seen.col == fn.col
									&& seen.rule == fn.rule && seen.message == fn.message
								;
							}
						;

						if( std::none_of(notes.cbegin(), notes.cend(), same_f) ){
							notes.push_back(fn);
						}
					}
				}

				// 자동교정 밖에 남은 위반(범위 안)을 manual 로 기록 — 사람·AI 인계 목록.
				for(
					Violation const &v
					: check_lines( settled, scan_lines(settled), final_newline )
				){
					if(v.row >= lo && v.row <= hi){
						notes.push_back({ v.row, v.col, v.rule, v.message, false, v.cat });
					}
				}

				std::sort(
					notes.begin(), notes.end(),
					[](Edit_note const &a, Edit_note const &b)->bool{
						return a.row != b.row ? a.row < b.row : a.col < b.col;
					}
				);

				return notes;
			}(),
			ok
		}
	;
}

