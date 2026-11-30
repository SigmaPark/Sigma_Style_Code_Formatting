/*  SPDX-FileCopyrightText: (c) 2026 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include "Test_Spacing.hpp"

#include "../sak_case.hpp"

//	Rule 8.4 attach law - binary-operator spacing and the word/bracket boundary (old 8.5 folded
//	in). sak checks only context-free operators (=, ==, ...); ambiguous +, <, * go to a subagent.

static auto Intro()->void{
	h2u::mdo
	<< h2u::Title(L"Rule 8.4 - Token and bracket-boundary spacing")
	<< L"`sak` checks spacing around context-free binary operators (`=`, `==`, `+=`, ...) "
	<< L"and the word/bracket boundary (`foo()` vs `foo ()`). Ambiguous tokens such as "
	<< L"`+`, `<`, `*` are left to the subagent (they may be unary, template, or pointer)."
	<< h2u::empty_line;
}

static auto Assign_cramped()->void{
	Lines const snippet = { "sum=a;" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_two("8.4", 0, "8.4", 0);

	sakt::render_case(L"`sum=a;` - flagged before and after `=`", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Assign_clean()->void{
	Lines const snippet = { "sum = a;" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"`sum = a;` - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Assign_missing_after()->void{
	Lines const snippet = { "value =base;" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_one("8.4", 0);

	sakt::render_case(L"`value =base;` - flagged (missing space after `=`)", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Assign_missing_before()->void{
	Lines const snippet = { "value= base;" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_one("8.4", 0);

	sakt::render_case(L"`value= base;` - flagged (missing space before `=`)", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Call_spaced_paren()->void{
	Lines const snippet = { "notify (result);" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_one("8.4", 0);

	sakt::render_case(L"`notify (result);` - flagged (space before `(`)", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Call_clean()->void{
	Lines const snippet = { "notify(result);" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"`notify(result);` - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Call_spaced_paren_2()->void{
	Lines const snippet = { "reset (count);" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_one("8.4", 0);

	sakt::render_case(L"`reset (count);` - flagged (space before `(`)", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Exponent_literal_clean()->void{
	Lines const  
		snippet
		= {
			"double const a = 1e-6;",
			"double const b = 2.5e+3;",
			"double const c = .5e-3 * 2;",
			"double const d = 0x1.8p-3;",
			"double const e = 1'000e-3f;",
			"double const f = 1.E+10L - a;"
		}
	;

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"exponent signs inside floating literals - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Exponent_lookalike_word()->void{
	Lines const snippet = { "int const s = e-6;" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_two("8.4", 0, "8.4", 0);

	sakt::render_case(L"`e-6` - flagged (`e` is a name, so `-` is an operator)", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Exponent_lookalike_name_tail()->void{
	Lines const snippet = { "int const q = x1e-6;" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_two("8.4", 0, "8.4", 0);

	sakt::render_case(L"`x1e-6` - flagged (`x1e` is a name, not a literal)", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Number_times_name_clean()->void{
	Lines const  
		snippet
		= {
			"auto g(double const t)->void{",
			"\tf(5 * t);",
			"\tf(t * 5);",
			"\tv = Vec3(0.5 * t, .3 * t, 1'000 * t);",
			"\th(t, 0x1F & t);",
			"}"
		}
	;

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"a number next to `*` / `&` is never a type - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Name_times_name_suspect()->void{
	Lines const snippet = { "auto g(double const t)->void{", "\tf(T * t);", "}" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_suspect("8.4", 1);

	sakt::render_case(L"`f(T * t)` - suspect (`T` may be a type)", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Name_angle_number_suspect()->void{
	Lines const snippet = { "auto g(double const t)->void{", "\tf(a < 5 > t);", "}" };

	auto const got = sakt::run_sak(snippet);

	std::vector<sakt::Expect> const  
		want{  { "8.4", 1, V_cat::suspect }, { "8.4", 1, V_cat::suspect }  }
	;

	sakt::render_case(L"`a < 5 > t` - suspect (a number can be a template argument)", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Prefixed_char_then_cramped_comma()->void{
	Lines const snippet = { "f(u8'a',b);", "f(case'a',b);" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_two("8.4", 0, "8.4", 1);

	sakt::render_case(L"`,` right after `u8'a'` / `case'a'` - still flagged", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Digit_separator_then_cramped_comma()->void{
	Lines const snippet = { "f(1'000,b);", "f(0xAB'CD'EF,b);" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_two("8.4", 0, "8.4", 1);

	sakt::render_case(L"`,` right after a digit-separated literal - still flagged", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

H2U_HOW2USE_TESTS(sakt::Test_, Spacing, /**/){
	::Intro,
	::Assign_cramped,
	::Assign_clean,
	::Assign_missing_after,
	::Assign_missing_before,
	::Call_spaced_paren,
	::Call_clean,
	::Call_spaced_paren_2,
	::Exponent_literal_clean,
	::Exponent_lookalike_word,
	::Exponent_lookalike_name_tail,
	::Number_times_name_clean,
	::Name_times_name_suspect,
	::Name_angle_number_suspect,
	::Prefixed_char_then_cramped_comma,
	::Digit_separator_then_cramped_comma
};
