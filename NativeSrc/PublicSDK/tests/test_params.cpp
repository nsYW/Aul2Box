#include <windows.h>
#include "module2.h"
#include "aul2_params.hpp"
#include <cstdio>

static std::atomic<int> version{1};
static PARAM_TYPE kind=PARAM_TYPE::NIL;
static int type_queries=0;
static volatile double value=0, flag=0;
using Standard=aul2_params::Arguments<version,2>;
using Strict=aul2_params::Arguments<version,2,true>;

#define REQUIRE(x) do { if (!(x)) { std::printf("Failure at line %d\n",__LINE__); return 1; } } while(0)

int main() {
    SCRIPT_MODULE_PARAM p{};
    REQUIRE(Standard::integer(&p,0,42)==42);
    p.get_param_num=[] {return 1;};
    p.get_param_int=[](int) {return 7;};
    p.get_param_type=[](int) {++type_queries; return kind;};
    p.get_param_boolean=[](int) {return false;};
    p.get_param_table_double=[](int,const char* key) {return std::strcmp(key,"has_x")==0?flag:value;};
    REQUIRE(Standard::integer(&p,-1,9)==9 && Standard::integer(&p,1,9)==9);
    REQUIRE(Standard::integer(&p,0,9)==7 && Standard::boolean(&p,0,false));
    REQUIRE(!Standard::table(&p,0) && Standard::table(&p,0,true));
    REQUIRE(type_queries==0);
    version.store(2);
    REQUIRE(Standard::integer(&p,0,9)==9 && Standard::boolean(&p,0,true));
    kind=PARAM_TYPE::BOOLEAN;
    REQUIRE(!Standard::boolean(&p,0,true));
    kind=PARAM_TYPE::TABLE;
    REQUIRE(Standard::table(&p,0));
    kind=PARAM_TYPE::STRING;
    REQUIRE(Standard::integer(&p,0,9)==7 && Strict::integer(&p,0,9)==9);
    REQUIRE(aul2_params::number(&p,0,"x",9)==9);
    flag=1;
    REQUIRE(aul2_params::number(&p,0,"x",9)==0);
    value=1e210;
    REQUIRE(aul2_params::table_float(&p,0,"x",9)==9);
    value=std::numeric_limits<double>::quiet_NaN();
    REQUIRE(aul2_params::number(&p,0,"x",9)==9);
    REQUIRE(aul2_params::table_bool(&p,0,"x",true));
    std::puts("Parameter versions, coercion, presence, and numeric range passed");
}
