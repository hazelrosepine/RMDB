    /* keywords are case insensitive */
%option caseless
    /* we don't need yywrap() function */
%option noyywrap
    /* we don't need yyunput() function */
%option nounput
    /* we don't need input() function */
%option noinput
    /* enable location */
%option bison-bridge
%option bison-locations

%{
    /* 词法分析把输入切分成关键字、标识符和字面量，供 yacc.y 中的语法规则使用。 */
#include "ast.h"
#include "yacc.tab.h"
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <limits>

// automatically update location
#define YY_USER_ACTION \
    yylloc->first_line = yylloc->last_line; \
    yylloc->first_column = yylloc->last_column; \
    for (int i = 0; yytext[i] != '\0'; i++) { \
        if(yytext[i] == '\n') { \
            yylloc->last_line++; \
            yylloc->last_column = 1; \
        } else { \
            yylloc->last_column++; \
        } \
    }

%}

alpha [a-zA-Z]
digit [0-9]
white_space ([ \t]|\xC2\xA0)+
new_line "\r"|"\n"|"\r\n"
sign "+"|"-"
identifier {alpha}(_|{alpha}|{digit})*
value_int {sign}?{digit}+
value_float {sign}?{digit}+\.({digit}+)?
value_string '[^']*'
single_op ";"|"("|")"|","|"*"|"="|">"|"<"|"."

%x STATE_COMMENT

%%
    /* block comment */
"/*" { BEGIN(STATE_COMMENT); }
<STATE_COMMENT>"*/" { BEGIN(INITIAL); }
<STATE_COMMENT>[^*] { /* ignore the text of the comment */ }
<STATE_COMMENT>\* { /* ignore *'s that aren't part of */ }
    /* single line comment */
"--".* { /* ignore single line comment */ }
    /* white space and new line */
{white_space} { /* ignore white space */ }
{new_line} { /* ignore new line */ }
    /* keywords */
"SHOW" { return SHOW; }
"BEGIN" { return TXN_BEGIN; }
"COMMIT" { return TXN_COMMIT; }
"ABORT" { return TXN_ABORT; }
"ROLLBACK" { return TXN_ROLLBACK; }
"TABLES" { return TABLES; }
"CREATE" { return CREATE; }
"TABLE" { return TABLE; }
"DROP" { return DROP; }
"DESC" { return DESC; }
"INSERT" { return INSERT; }
"INTO" { return INTO; }
"VALUES" { return VALUES; }
"DELETE" { return DELETE; }
"FROM" { return FROM; }
"WHERE" { return WHERE; }
"UPDATE" { return UPDATE; }
"SET" { return SET; }
"SELECT" { return SELECT; }
"COUNT" { return COUNT; }
"MIN" { return MIN; }
"MAX" { return MAX; }
"SUM" { return SUM; }
"AS" { return AS; }
"LIMIT" { return LIMIT; }
"INT" { return INT; }
"BIGINT" { return BIGINT; }
"DATETIME" { return DATETIME; }
"CHAR" { return CHAR; }
"FLOAT" { return FLOAT; }
"INDEX" { return INDEX; }
"AND" { return AND; }
"JOIN" {return JOIN;}
"EXIT" { return EXIT; }
"HELP" { return HELP; }
"ORDER" { return ORDER; }
"BY" {  return BY;  }
"ASC" { return ASC; }
    /* operators */
">=" { return GEQ; }
"<=" { return LEQ; }
"<>" { return NEQ; }
{single_op} { return yytext[0]; }
    /* id */
    /* 普通标识符的原始文本保存在语义值里，后续作为表名或列名使用。 */
{identifier} {
    yylval->sv_str = yytext;
    return IDENTIFIER;
}
    /* literals */
    /* 整数、浮点数和字符串分别写入对应的语义值，语法规则会据此创建 AST 字面量。 */
{value_int} {
    // 十进制解析保留正负号，并在缩窄到 INT 或 BIGINT 之前检查溢出。
    char* end = nullptr;
    errno = 0;
    const long long value = std::strtoll(yytext, &end, 10);
    if (errno == ERANGE || end != yytext + yyleng ||
        value < std::numeric_limits<std::int64_t>::min() ||
        value > std::numeric_limits<std::int64_t>::max()) {
        // 由语义分析器报告 BIGINT 越界，保证 SQL 错误写入 output.txt。
        yylval->sv_bigint.reset();
        return VALUE_BIGINT;
    }
    if (value >= std::numeric_limits<int>::min() && value <= std::numeric_limits<int>::max()) {
        yylval->sv_int = static_cast<int>(value);
        return VALUE_INT;
    }
    yylval->sv_bigint = static_cast<std::int64_t>(value);
    return VALUE_BIGINT;
}
{value_float} {
    yylval->sv_float = atof(yytext);
    return VALUE_FLOAT;
}
{value_string} {
    yylval->sv_str = std::string(yytext + 1, strlen(yytext) - 2);
    return VALUE_STRING;
}
    /* EOF */
<<EOF>> { return T_EOF; }
    /* unexpected char */
. { return INVALID_INPUT; }
%%
