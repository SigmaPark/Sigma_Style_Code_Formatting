/*  SPDX-FileCopyrightText: (c) 2026 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include "Test_Keyword_Position.hpp"

#include "../sak_case.hpp"

static auto Intro()->void{
	h2u::mdo
	<< h2u::Title(L"Rule 3 - `constexpr` in a declaration that has no type to follow")
	<< L"`constexpr` follows what it qualifies. A constructor, a destructor and a conversion "
	<< L"function declare no type, so there is nothing to follow and `constexpr` stands right "
	<< L"before the declarator. Wherever a type is written, `constexpr` still follows it."
	<< h2u::empty_line;
}

static auto Constructor_ok()->void{
	Lines const  
		snippet
		= {
			"struct Foo{",
			"\tconstexpr Foo(int const v) noexcept : _v(v){}",
			"",
			"\tint _v;",
			"};"
		}
	;

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"a `constexpr` constructor - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Explicit_constructor_ok()->void{
	Lines const  
		snippet
		= {
			"struct Foo{",
			"\tint _v;",
			"",
			"\texplicit constexpr Foo(int const v) noexcept : _v(v){}",
			"};"
		}
	;

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"`explicit constexpr` constructor - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Destructor_ok()->void{
	Lines const snippet = { "struct Foo{", "\tint _v;", "", "\tconstexpr ~Foo() = default;", "};" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"a `constexpr` destructor - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Conversion_ok()->void{
	Lines const  
		snippet
		= {
			"struct Foo{",
			"\tint _v;",
			"",
			"\tconstexpr operator bool() const noexcept{ return _v != 0; }",
			"};"
		}
	;

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"a `constexpr` conversion function - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Out_of_class_ok()->void{
	Lines const  
		snippet
		= {
			"constexpr Foo::Foo(int const v) noexcept : _v(v){}",
			"constexpr ns::Foo::~Foo(){}",
			"constexpr Foo::operator bool() const noexcept{ return _v != 0; }"
		}
	;

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_none();

	sakt::render_case(L"`constexpr` definitions outside the class - clean", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Typed_variable()->void{
	Lines const snippet = { "constexpr Foo origin{ 0 };" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_one("3", 0);

	sakt::render_case(L"`constexpr` before a user-defined type - flagged", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Typed_function()->void{
	Lines const  
		snippet
		= {
			"struct Foo{",
			"\tint _v;",
			"",
			"\tconstexpr auto get() const noexcept->int{ return _v; }",
			"};"
		}
	;

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_one("3", 3);

	sakt::render_case(L"`constexpr` before the `auto` of a function - flagged", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Before_explicit()->void{
	Lines const  
		snippet
		= {
			"struct Foo{",
			"\tint _v;",
			"",
			"\tconstexpr explicit Foo(int const v) noexcept : _v(v){}",
			"};"
		}
	;

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_one("3", 3);

	sakt::render_case(L"`constexpr` before `explicit` - flagged", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}

static auto Parenthesized_type()->void{
	Lines const snippet = { "int const zero = 0;", "constexpr decltype(zero) one = 1;" };

	auto const got = sakt::run_sak(snippet);
	auto const want = sakt::expect_one("3", 1);

	sakt::render_case(L"`constexpr` before `decltype(...)` - flagged", snippet, got);

	H2U_ASSERT( sakt::matches(got, want) );
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

H2U_HOW2USE_TESTS(sakt::Test_, Keyword_Position, /**/){
	::Intro,
	::Constructor_ok,
	::Explicit_constructor_ok,
	::Destructor_ok,
	::Conversion_ok,
	::Out_of_class_ok,
	::Typed_variable,
	::Typed_function,
	::Before_explicit,
	::Parenthesized_type
};
