/*  SPDX-FileCopyrightText: (c) 2020 Jin-Eon Park <greengb@naver.com> <sigma@gm.gist.ac.kr>
*   SPDX-License-Identifier: MIT License
*/
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <string>
#include <system_error>
#include <vector>
#include <list>

#include "lexer.hpp"
#include "check.hpp"

namespace fs = std::filesystem;

namespace sak{
	struct Line_range;
	struct Raw_file;
	struct Tally;
	struct Options;

	static auto Read_lines(std::string const &path)->Lines;
	static auto is_target_source(fs::path const &p)->bool;
	static auto Collect_sources(fs::path const &dir, bool const recur)->std::list<std::string>;
	static auto Parse_line_range(std::string const &s)->std::optional<Line_range>;
	static auto Parse_args(std::vector<std::string> const &args)->std::optional<Options>;
	static auto Read_raw(std::string const &path)->std::optional<Raw_file>;
	static auto Check_file(std::string const &path, Line_range const range)->Tally;
	static void Dump_classes(std::string const &path);

	static void Replace_file(
		std::string const &path, Lines const &lines, std::vector<std::string> const &terms
	);

	static auto Edit_file(
		std::string const &path, Line_range const range, bool const dry
	)->std::size_t;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// 1-기준 [start, end] 라인 범위. 기본값은 파일 전체.
struct sak::Line_range{
	std::size_t start;
	std::size_t end;

	static Line_range const Whole_file;
};

sak::Line_range const sak::Line_range::Whole_file{ 1, std::numeric_limits<std::size_t>::max() };

// 원문 바이트를 행 내용과 종결자로 갈라 담는다 — edit 이 개행 종류·마지막 개행을 그대로 보존한다.
struct sak::Raw_file{
	Lines contents;
	std::vector<std::string> terms;

	auto ends_with_newline() const->bool{ return terms.empty() || !terms.back().empty(); }
};

struct sak::Tally{
	std::size_t hits, suspects;
};

struct sak::Options{
	bool edit_mode, recur, dry, classes;
	std::optional<Line_range> range;
	std::string target;
};
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// 파일을 행 단위로 읽는다(말미의 '\r' 는 제거).
auto sak::Read_lines(std::string const &path)->Lines{
	Lines lines;

	std::ifstream in(path);

	for( std::string line; std::getline(in, line); lines.push_back(line) ){
		if(!line.empty() && line.back() == '\r'){
			line.pop_back();
		}
	}

	return lines;
}

// 검사 대상 확장자(.cpp .hpp .cu .cuh .h)를 가진 일반 파일인지 판별한다.
auto sak::is_target_source(fs::path const &p)->bool{
	if( std::error_code ec; !fs::is_regular_file(p, ec) ){
		return false;
	}

	std::string const  
		ext
		= [e = p.extension().string()]() mutable->std::string{
			std::transform(
				e.cbegin(), e.cend(), e.begin(),
				[](char const c)->char{
					return static_cast<char>(  std::tolower( static_cast<unsigned char>(c) )  );
				}
			);

			return e;
		}()
	;

	return ext == ".cpp" || ext == ".hpp" || ext == ".cu" || ext == ".cuh" || ext == ".h";
}

// dir 아래의 대상 소스 경로(검사용 전체 경로)를 모은다. recursive면 하위까지.
// 출력은 사전식 정렬.
auto sak::Collect_sources(fs::path const &dir, bool const recur)->std::list<std::string>{
	auto const  
		gather_f
		= [](auto it)->std::list<std::string>{
			std::list<std::string> out;

			for( decltype(it) const end; it != end; ++it ){
				if( is_target_source(it->path()) ){
					out.emplace_back(it->path().generic_string());
				}
			}

			out.sort();

			return out;
		}
	;

	std::error_code ec;

	return
		recur ? gather_f( fs::recursive_directory_iterator(dir, ec) )
		: gather_f( fs::directory_iterator(dir, ec) )
	;
}

// "a:b" / "a:" / ":b" 를 파싱한다. 양쪽 모두 1 이상이어야 하며 start <= end.
auto sak::Parse_line_range(std::string const &s)->std::optional<Line_range>{
	std::size_t const colon = s.find(':');

	if(colon == std::string::npos){
		return std::nullopt;
	}

	auto const  
		bound_f
		= [](std::string const &tok, std::size_t const fallback)->std::optional<std::size_t>{
			if(tok.empty()){
				return fallback;
			}

			auto const  
				is_digit_f
				= [](char const c)->bool{
					return std::isdigit( static_cast<unsigned char>(c) ) != 0;
				}
			;

			if( !std::all_of(tok.cbegin(), tok.cend(), is_digit_f) ){
				return std::nullopt;
			}

			try{
				unsigned long long const v = std::stoull(tok);

				return v < 1 ? std::nullopt : std::optional<std::size_t>(v);
			}
			catch(...){
				return std::nullopt;
			}
		}
	;

	std::optional<std::size_t> const  
		start = bound_f( s.substr(0, colon), Line_range::Whole_file.start ),
		end = bound_f( s.substr(colon + 1), Line_range::Whole_file.end )
	;

	if(!start || !end || *start > *end){
		return std::nullopt;
	}

	return Line_range{ *start, *end };
}

auto sak::Parse_args(std::vector<std::string> const &args)->std::optional<Options>{
	// 첫 토큰이 edit 이면 edit 모드, 나머지 인수는 기존 파서에 그대로 흘린다.
	Options o{ !args.empty() && args[0] == "edit", false, false, false, std::nullopt, "" };

	for(std::size_t i = o.edit_mode ? 1 : 0; i < args.size(); ++i){
		std::string const &a = args[i];

		if(a == "-r"){
			o.recur = true;
		}
		else if(a == "-n" || a == "--dry-run"){
			o.dry = true;
		}
		else if(a == "--classes"){
			o.classes = true;
		}
		else if(a == "-b"){
			if(++i >= args.size()){
				std::cerr << "error: -b requires a range argument (e.g. 3:50, 3:, :50)\n";

				return std::nullopt;
			}

			o.range = Parse_line_range(args[i]);

			if(!o.range){
				std::cerr << "error: invalid -b range: " << args[i] << "\n";

				return std::nullopt;
			}
		}
		else if(o.target.empty()){
			o.target = a;
		}
		else{
			std::cerr << "error: unexpected argument: " << a << "\n";

			return std::nullopt;
		}
	}

	if(o.target.empty()){
		return std::nullopt;
	}

	return o;
}

// 파일을 바이너리로 읽어 Raw_file 로 분해한다(내용은 Read_lines 와 동일하게 '\r' 를 뗀다).
// 열기 실패면 빈 optional.
auto sak::Read_raw(std::string const &path)->std::optional<Raw_file>{
	std::ifstream in(path, std::ios::binary);

	if(!in){
		return std::nullopt;
	}

	std::string const buf{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
	std::size_t const n = buf.size();
	Raw_file out;

	for(std::size_t i = 0; i < n;){
		std::size_t const j = std::min( buf.find('\n', i), n );
		bool const has_nl = j < n, has_cr = j > i && buf[j - 1] == '\r';

		out.contents.push_back(  buf.substr( i, j - i - (has_cr ? 1 : 0) )  );
		out.terms.push_back( std::string(has_cr ? "\r" : "") + (has_nl ? "\n" : "") );
		i = has_nl ? j + 1 : n;
	}

	return out;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

// 한 파일을 검사해 위반을 출력하고, 위반 개수를 돌려준다. 범위 밖의 위반은 건너뛴다.
// 용의는 [suspect] 로 함께 출력하되 반환값(=종료코드)에 넣지 않고 suspects 로만 센다.
auto sak::Check_file(std::string const &path, Line_range const range)->Tally{
	std::optional<Raw_file> const raw = Read_raw(path);

	if(!raw){
		std::cerr << "error: cannot read: " << path << "\n";

		return{ 0, 0 };
	}

	Lines const &lines = raw->contents;
	Tally tally{ 0, 0 };

	for(
		Violation const &v
		: check_lines( lines, scan_lines(lines), raw->ends_with_newline() )
	){
		if(
			std::size_t const line_no = static_cast<std::size_t>(v.row) + 1;
			line_no < range.start || line_no > range.end
		){
			continue;
		}

		bool const is_suspect = v.cat == V_cat::suspect;

		std::cout
		<< path << ":" << v.row + 1 << ":" << v.col + 1
		<< " [" << v.rule << "] " << v.message
		<< (is_suspect ? " [suspect]" : "") << "\n";

		++(is_suspect ? tally.suspects : tally.hits);
	}

	return tally;
}

// 검증용 — 표기 판정 스트림을 그대로 덤프한다(개발자 진단용 숨은 플래그).
void sak::Dump_classes(std::string const &path){
	Lines const lines = Read_lines(path);

	for(  std::string const &s : render_classes( lines, scan_lines(lines) )  ){
		std::cout << path << ":" << s << "\n";
	}
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

void sak::Replace_file(
	std::string const &path, Lines const &lines, std::vector<std::string> const &terms
){
	std::string const tmp = path + ".sak_tmp";

	{
		std::ofstream fout(tmp, std::ios::binary | std::ios::trunc);

		if(!fout){
			std::cerr << "error: cannot write: " << path << "\n";

			return;
		}

		for(std::size_t i = 0; i < lines.size(); ++i){
			fout << lines[i] << terms[i];
		}
	}

	std::error_code ec;
	fs::rename(tmp, path, ec);

	if(ec){
		std::cerr << "error: cannot replace: " << path << "\n";
	}
}

// 한 파일을 edit 한다. 자동교정·범위밖(manual) 기록을 출력하고, dry 가 아니면 원자적으로 쓴다.
// 남은 manual 위반 개수를 돌려준다(종료코드용).
auto sak::Edit_file(std::string const &path, Line_range const range, bool const dry)->std::size_t{
	std::optional<Raw_file> const raw = Read_raw(path);

	if(!raw){
		std::cerr << "error: cannot read: " << path << "\n";

		return 0;
	}

	// range(1-기준 [start,end]) 를 edit_lines 용 0-기준 포함범위 [lo,hi] 로 바꾼다.
	int const  
		int_max = std::numeric_limits<int>::max(),
		lo = range.start > 1 ? static_cast<int>(range.start) - 1 : 0,
		hi
		= range.end >= static_cast<std::size_t>(int_max) ? int_max
		: static_cast<int>(range.end) - 1
	;

	Edit_result const res = edit_lines(raw->contents, lo, hi, raw->ends_with_newline());

	if(!res.ok){
		std::cerr << path << ": edit aborted (regression gate failed); left unchanged\n";

		return 0;
	}

	for(Edit_note const &note : res.notes){
		std::cout
		<< path << ":" << note.row + 1 << ":" << note.col + 1
		<< " [" << note.rule << "] " << note.message
		<< (note.cat == V_cat::suspect ? " [suspect]" : note.fixed ? " (fixed)" : " [manual]")
		<< "\n";
	}

	if(!dry && res.lines != raw->contents){
		Replace_file(path, res.lines, raw->terms);
	}

	return
		static_cast<std::size_t>(
			std::count_if(
				res.notes.cbegin(), res.notes.cend(),
				[](Edit_note const &note)->bool{
					return note.cat == V_cat::violation && !note.fixed;
				}
			)
		)
	;
}
//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

auto main(int const argc, char const * const *argv)->int{
	std::optional<sak::Options> const opt = sak::Parse_args({ argv + 1, argv + argc });

	if(!opt){
		std::cerr
		<< "usage:\n"
		<< "  sak <file>\n"
		<< "  sak <directory> [-r]\n"
		<< "  sak <file> -b <start>:<end>    (e.g. 3:50, 3:, :50)\n"
		<< "  sak edit <file|directory> [-r] [-b <start>:<end>] [-n|--dry-run]\n";

		return 2;
	}

	if(opt->range && opt->recur){
		std::cerr << "error: -b cannot be combined with -r\n";

		return 2;
	}

	if(opt->dry && !opt->edit_mode){
		std::cerr << "error: -n/--dry-run is only valid with 'edit'\n";

		return 2;
	}

	if(opt->classes && opt->edit_mode){
		std::cerr << "error: --classes is a check-mode diagnostic\n";

		return 2;
	}
	//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$//--//--//--//--//-$

	std::string const &target = opt->target;
	sak::Line_range const range = opt->range.value_or(sak::Line_range::Whole_file);

	if( std::error_code ec; fs::is_regular_file(target, ec) ){
		if(opt->recur){
			std::cerr << "error: -r requires a directory\n";

			return 2;
		}

		if(opt->edit_mode){
			return sak::Edit_file(target, range, opt->dry) == 0 ? 0 : 1;
		}

		if(opt->classes){
			sak::Dump_classes(target);

			return 0;
		}

		return sak::Check_file(target, range).hits == 0 ? 0 : 1;
	}

	if( std::error_code ec; fs::is_directory(target, ec) ){
		if(opt->range){
			std::cerr << "error: -b requires a file, not a directory\n";

			return 2;
		}

		std::list<std::string> const sources = sak::Collect_sources(target, opt->recur);

		if(opt->edit_mode){
			std::size_t const  
				manual
				= std::accumulate(
					sources.cbegin(), sources.cend(), std::size_t{ 0 },
					[range, dry = opt->dry](std::size_t const sum, std::string const &f)
					->std::size_t{
						return sum + sak::Edit_file(f, range, dry);
					}
				)
			;

			std::cout
			<< "[sak edit] " << sources.size() << " file(s), " << manual << " manual item(s)\n";

			return manual == 0 ? 0 : 1;
		}

		if(opt->classes){
			for(std::string const &f : sources){
				sak::Dump_classes(f);
			}

			return 0;
		}

		sak::Tally total{ 0, 0 };

		for(std::string const &f : sources){
			sak::Tally const t = sak::Check_file(f, range);

			total.hits += t.hits;
			total.suspects += t.suspects;
		}

		std::cout << "[sak] " << sources.size() << " file(s), " << total.hits << " violation(s)";

		if(total.suspects != 0){
			std::cout << ", " << total.suspects << " suspect(s)";
		}

		std::cout << "\n";

		return total.hits == 0 ? 0 : 1;
	}

	std::cerr << "error: no such file or directory: " << target << "\n";

	return 2;
}

