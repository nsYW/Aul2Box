// Test graph qualification separately from the D3D11 compositor and the
// paired real-host captures in Tools/host_regression/draw_cases.py.
#include "../src/scene_output.hpp"
#include "../src/layer_clip.hpp"
#include "../src/media_depth.hpp"
#include "../src/common_mesh3d.hpp"

using namespace mesh3d::scene_output;

namespace {
struct Effect {
    LPCWSTR name;
    LPCSTR value="";
    int type=EDIT_HANDLE::EFFECT_TYPE_FILTER;
    bool enabled=true;
};

Effect in{L"図形","",EDIT_HANDLE::EFFECT_TYPE_INPUT};
Effect out{standard,"通常",EDIT_HANDLE::EFFECT_TYPE_OUTPUT};
Effect first{L"ぼかし"}, second{L"色調補正"};
EFFECT_HANDLE chain[]={&in,&first,&second,&out};
int failures=0;

void expect(bool ok,const char* label) {
    if (!ok) {
        std::fprintf(stderr,"[FAIL] %s\n",label);
        ++failures;
    }
}
void test_media_depth() {
    using namespace DirectX;
    using namespace mesh3d;
    OBJECT_IMAGE_PARAM p{};
    p.sx=p.sy=p.sz=1;
    const auto group=XMMatrixScaling(2,3,1)*XMMatrixRotationX(.45f)*XMMatrixTranslation(.1f,.2f,-1);
    const auto planeA=media_support(p,nullptr,group,256);
    p.x=31.5f; p.y=-79; p.rz=42; p.sx=-.7f; p.sy=.25f; p.cx=10; p.cy=-11;
    const auto planeB=media_support(p,nullptr,group,256);
    expect(planeA.y!=0 && planeA.w!=0 && !std::memcmp(&planeA,&planeB,sizeof(planeA)),
           "an orbit sees the same plane after changing a card inside a transformed group");
    p.z=.0005f;
    expect(planeA.w!=media_support(p,nullptr,group,256).w,"real small depth differences survive");
    p.z=0;
    VERTEX_COLOR vertices[3]{};
    ScriptBatch batch{vertices,3,0,true,true,false};
    const auto flat=media_support(p,&batch,XMMatrixIdentity(),256);
    expect(flat.z==1 && !flat.w,"flat polygon matches unshifted media");
    vertices[1].z=.0001f;
    expect(!media_support(p,&batch,XMMatrixIdentity(),256).z,"never flatten a varying-depth batch");

    XMFLOAT4X4 projection,view;
    XMStoreFloat4x4(&projection,XMMatrixPerspectiveFovRH(.8f,16.f/9,.08f,250.f));
    const auto orbit=XMMatrixLookAtRH(XMVectorSet(3,0,4,1),XMVectorZero(),XMVectorSet(0,1,0,0));
    XMStoreFloat4x4(&view,XMMatrixTranspose(orbit));
    const auto eq=media_equation(flat,view.m,projection,640,360);
    auto hit=[&](float x) {return eq.w/(eq.x*x+eq.y*180+eq.z);};
    expect(std::abs(hit(320)+5)<1.e-5f && hit(100)!=hit(500),"oblique view ray intersection");
    for (float x:{-1.f,.5f,1.f}) {
        XMFLOAT3 projected;
        XMStoreFloat3(&projected,XMVector3Project(XMVectorSet(x,0,0,1),0,0,640,360,0,1,
                                                   XMLoadFloat4x4(&projection),orbit,XMMatrixIdentity()));
        expect(std::abs(hit(projected.x)-(.6f*x-5.f))<1.e-5f,"projected point recovers view depth");
    }
    MediaOrder order{};
    order.add(101,{flat,4});
    order.add(125,{flat,4});
    order.add(210,{flat,2});
    expect(order.first_sibling({flat,2})==126 && !order.first_sibling({flat,4}),
           "only consecutive pieces on one plane share coverage");
    expect(order.mode({flat,5})==0 && order.mode({flat,1})==1 && order.mode({flat,4})==0,
           "front, back and same-layer order");
    expect(order.mode({planeA,1})==order.mode({planeA,5}),"intersection order is independent of layer");
    unsigned table[2]{};
    order.encode(table,{flat,3});
    expect(order.mode({flat,3})==2 && table[0]==125 && table[1]==(210u|0x80000000u),
           "interleaved callbacks preserve timeline priority");

    // Regression: MediaOrder::add past capacity must not overflow ranges[]
    MediaOrder big{};
    for (unsigned i=0;i<MediaOrder::capacity+32u;++i) {
        big.add(i+1u,{XMFLOAT4(0,0,1,static_cast<float>(i)),static_cast<int>(i)});
    }
    expect(big.count==MediaOrder::capacity &&
           big.ranges[MediaOrder::capacity-1u].end==MediaOrder::capacity+32u,
           "MediaOrder::add clamps at capacity without buffer overflow");

    // Regression: utf8_to_wide / cp932_to_wide guard against len > INT_MAX truncation
    const size_t huge_len = static_cast<size_t>((std::numeric_limits<int>::max)()) + 16u;
    expect(utf8_to_wide("abc", huge_len).empty(), "utf8_to_wide rejects len > INT_MAX");
    expect(cp932_to_wide("abc", huge_len).empty(), "cp932_to_wide rejects len > INT_MAX");
}
} // namespace

int main() {
    test_media_depth();
    EDIT_SECTION edit{};
    edit.find_effect=[](OBJECT_HANDLE,LPCWSTR name)->EFFECT_HANDLE {
        return std::wcscmp(name,standard) ? nullptr : &out;
    };
    edit.get_effect_list=[](OBJECT_HANDLE,EFFECT_HANDLE* items,int count) {
        if (count<4) return 0;
        std::copy_n(chain,4,items);
        return 4;
    };
    edit.get_effect_enable=[](EFFECT_HANDLE h) { return static_cast<Effect*>(h)->enabled; };
    edit.get_effect_name=[](EFFECT_HANDLE h) { return static_cast<Effect*>(h)->name; };
    edit.get_effect_type_flag=[](EFFECT_HANDLE h,int* type,int* flags) {
        *type=static_cast<Effect*>(h)->type;
        *flags=EDIT_HANDLE::EFFECT_FLAG_VIDEO;
        return true;
    };
    edit.get_effect_item_value=[](EFFECT_HANDLE h,LPCWSTR key)->LPCSTR {
        auto& effect=*static_cast<Effect*>(h);
        std::wstring_view n(effect.name), k(key);
        if (n==L"スクリプト制御" && k==L"スクリプト") return effect.value;
        if (((n==standard || n==basic) && k==L"合成モード") ||
            (n==control && k==L"対象レイヤー数") ||
            ((n==L"雪" || n==L"雨") && k==L"単一オブジェクト化") ||
            ((n==L"画面外から登場" || n==L"画面外から登場@ExEdit_Plus") && k==L"数") ||
            (n==L"テキスト" && k==L"文字毎に個別オブジェクト") ||
            (n==L"画像ループ" && k==L"個別オブジェクト") ||
            (n==L"ドロップシャドウ" && k==L"影を別オブジェクトで描画"))
            return effect.value;
        return nullptr;
    };

    int blend=-1;
    auto single=[&]{ return single_media(edit,&chain,blend); };
    auto multiple=[&]{
        ImagePath path;
        return eligible_media(edit,&chain,blend,&path) && path.split && !single();
    };
    expect(single() && blend==0,"ordinary image chain");
    {
        using namespace aul2box::motion;
        first={L"スクリプト制御","obj.ox=obj.ox+obj.frame*3;obj.rz=obj.rz+math.sin(obj.time*7)*17"};
        expect(single(),"script control with only motion assignments");
        Program p;
        float values[variables]={5};
        expect(Parser::compile(first.value,p) && p.run(values,4,0.25) &&
               values[0]==17 && values[5]==float(std::sin(1.75)*17),"live frame and time");
        expect(Parser::compile("obj.oy = -2*(3 + 4); obj.oz=math.abs(obj.oy)-math.cos(math.pi);",p) &&
               p.run(values,0,0) && values[1]==-14 && values[2]==15,"sequential assignment");
        for (auto s:{"", "obj.ox=1;obj.draw()", "obj.ox=1--4","obj.ox=obj.unknown",
                     "obj.ox=1; obj.effect()", "obj.alpha=1/0","obj.ox=1..2","obj.ry=math.random()",
                     "obj.oy=1+","obj.ox=2\nobj.oy=3", "obj.ox=1e309","obj.rz=0;obj.ox=1;foo()"}) {
            first.value=s;
            expect(!single() && !Parser::compile(s,p) && !p.count,"reject unproved script");
        }
        const std::string long_expr="obj.ox="+std::string(200,'(')+"1"+std::string(200,')');
        expect(!Parser::compile(long_expr,p),"bounded expression nesting");
        std::string long_sum="obj.ox=1";
        for (int i=0;i<70;++i) long_sum+="+1";
        expect(!Parser::compile(long_sum,p),"bounded instruction count");
        first={L"ぼかし"};
    }
    for (auto name:{L"雪",L"雨"}) {
        in.name=name;
        ImagePath path;
        in.value="0";
        expect(!eligible_media(edit,&chain,blend,&path),"default particle drawing is private");
        in.value="1";
        expect(!eligible_media(edit,&chain,blend,&path),
               "combined rain and snow still have intermediate passes");
    }
    in.value="";
    for (auto name:{L"フレームバッファ",L"直前オブジェクト",L"周辺ボケ光量"}) {
        in.name=name;
        ImagePath path;
        expect(eligible_media(edit,&chain,blend,&path) && path.flat_only && !single(),
               "flat readers must not enter mask and depth paths");
        expect(!clip_member(edit,&chain),"frame readers must not provide or receive part masks");
        first.name=L"オブジェクト分割";
        expect(!eligible_media(edit,&chain,blend),"split reader requires host evaluation");
        first.name=L"ぼかし";
    }
    edit.find_effect=[](OBJECT_HANDLE,LPCWSTR name)->EFFECT_HANDLE {
        return std::wcscmp(name,out.name) ? nullptr : &out;
    };
    in.name=L"図形";
    out.name=basic;
    ImagePath flat;
    expect(eligible_media(edit,&chain,blend,&flat) && flat.flat_only && !single(),
           "Basic Output supplies only an unmasked flat image");
    out.name=standard;
    for (auto name:{L"集中線",L"カウンター",L"扇型",L"多角形",L"光学と質感@Aul2Box_GFX",
                    L"集中線@ExEdit_Plus",L"扇型@ExEdit_Plus"}) {
        in.name=name;
        expect(single(),"image input");
    }
    for (auto name:{L"走査線",L"星",L"光学と質感@Other",L"立方体(カメラ制御)"}) {
        in.name=name;
        expect(!single(),"refuse direct draws, framebuffer readers and other bundles");
    }
    in.name=L"テキスト";
    in.value="1";
    first={L"オブジェクト分割"};
    second={L"ドロップシャドウ","1"};
    expect(multiple(),"text, division and separated shadow cannot supply an entire mask");
    expect(clip_member(edit,&chain),"individual output parts may accumulate and receive host coverage");
    first={L"画像ループ","1"};
    in.value="0";
    expect(multiple(),"individual tiles and shadow");
    ImagePath separate{};
    expect(eligible_media(edit,&chain,blend,&separate) && separate.media_shadow,
           "separate media shadow requires the deferred camera pass");
    second.value="0";
    expect(eligible_media(edit,&chain,blend,&separate) && separate.split && !separate.media_shadow,
           "split tiles with a merged shadow keep native camera projection");
    first.value=second.value="0";
    expect(single(),"flat tile and shadow");
    first.value="invalid";
    expect(!single(),"unknown split setting");
    first={L"簡易変形"};
    for (auto name:{L"画面外から登場",L"画面外から登場@ExEdit_Plus"}) {
        second={name,"1"};
        expect(single(),"single off-screen entrance");
        for (auto count:{"2","1,2","1.1","","0","10"}) {
            second.value=count;
            expect(!single(),"multiple, animated or unrecognized copy counts");
        }
        second.value=nullptr;
        expect(!single(),"missing copy count");
    }
    second={L"ハレーション@Aul2Box_Color"};
    first={L"2D間接光@Aul2Box_Light"};
    expect(single(),"verified one-image suite chain");
    for (auto name:{L"ランダムフィルタ@Aul2Box_Stylize",L"ハレーション@Aul2Box_Color2",
                    L"簡易変形(カメラ制御)",L"スクリプト制御",L"仮想バッファ出力"}) {
        second.name=name;
        expect(!single(),"do not bypass unknown, dynamic or self-drawn effects");
    }
    second.enabled=false;
    expect(single(),"disabled non-image effect");
    out.value="unknown";
    expect(!single(),"unknown blend");
    out.value="通常";
    out.enabled=false;
    expect(!single(),"disabled standard output");
    out.enabled=true;
    edit.find_effect=[](OBJECT_HANDLE,LPCWSTR name)->EFFECT_HANDLE {
        return std::wcscmp(name,control) ? nullptr : &in;
    };
    edit.get_effect_list=[](OBJECT_HANDLE,EFFECT_HANDLE* items,int count) {
        if (count<3) return 0;
        std::copy_n(chain,3,items);
        return 3;
    };
    first={L"ぼかし"};
    second={L"色調補正"};
    expect(image_group(edit,&chain),"inner group with two image filters");
    first.name=L"スクリプト制御";
    first.value="obj.ox=obj.ox+obj.frame*2";
    expect(image_group(edit,&chain),"inner group pure motion");
    first.value="obj.effect('方向ブラー','角度',-36,'範囲',15);";
    expect(image_group(edit,&chain),"inner group literal image operation");
    for (auto text:{"obj.effect('ぼかし','範囲',v)", "obj.effect('色ずれ','角度',1,'角度',2)",
                    "obj.effect('モザイク','サイズ',3);obj.draw()", "obj.effect('方向ブラー','範囲',12)",
                    "obj.effect('ぼかし','範囲',2.5)", "obj.effect('ミラー','境目調整',1)"}) {
        first.value=text;
        expect(!image_group(edit,&chain),"reject dynamic, ambiguous or pose-changing calls");
    }
    first.value="obj.ox=5;obj.draw()";
    expect(!image_group(edit,&chain),"inner group drawing scripts stay on host");
    first={L"ぼかし"};
    for (auto name:{L"グラデーション",L"特定色域変換",L"クロマキー",L"ルミナンスキー",
            L"カラーキー",L"エッジ抽出",L"クリッピング",L"斜めクリッピング",L"扇クリッピング",
            L"リサイズ",L"領域拡張",L"レンズブラー",L"放射ブラー",L"方向ブラー",L"境界ぼかし",
            L"ノイズ除去",L"グロー",L"発光",L"閃光",L"拡散光",L"凸エッジ",L"拡張色調補正",
            L"グラデーションマップ",L"ノイズ",L"波紋",L"ラスター",L"極座標変換",L"縁取り",
            L"振動",L"座標",L"拡大率",L"透明度",L"回転",L"枠線",L"ローテーション",
            L"マスク",L"フェード",L"ワイプ"}) {
        second.name=name;
        expect(image_group(edit,&chain) && stock_image_filter(name),
               "group and individual chain share an image filter");
    }
    for (auto name:{L"画像ループ",L"ドロップシャドウ",L"オフスクリーン描画",
            L"ディスプレイスメントマップ",L"ぼかし@Other",L"スクリプト制御"}) {
        second.name=name;
        expect(!image_group(edit,&chain),"unverified group effects keep host output");
    }
    for (auto name:{L"画像ループ",L"ドロップシャドウ"}) {
        second={name,"0"};
        bool parts=false;
        expect(image_group(edit,&chain,&parts) && !parts,"static grouped single-image repeat and shadow");
        second.value="1";
        bool shadow=false;
        expect(image_group(edit,&chain,&parts,&shadow) && parts &&
               shadow==(std::wstring_view(name)==L"ドロップシャドウ"),
               "grouped separate shadows and tiles");
        for (auto value:{"1","0,1",""}) {
            second.value=value;
            expect(!image_group(edit,&chain),"group repeat cannot duplicate the output chain");
            if (std::strcmp(value,"1")) expect(!image_group(edit,&chain,&parts),"unknown group split value");
        }
        second.value=nullptr;
        expect(!image_group(edit,&chain),"missing grouped repeat flag");
    }
    second.name=L"オブジェクト分割";
    expect(!image_group(edit,&chain),"group split not eligible");
    bool parts=false;
    expect(image_group(edit,&chain,&parts) && parts,"part-aware inner split callback");
    second.name=output;
    expect(!image_group(edit,&chain),"inner output must remain independent");
    second.enabled=false;
    expect(image_group(edit,&chain),"disabled inner effect");
    in.enabled=false;
    expect(!image_group(edit,&chain),"disabled inner group control");
    in.enabled=true;
    edit.find_effect=[](OBJECT_HANDLE,LPCWSTR name)->EFFECT_HANDLE {
        return std::wcscmp(name,standard) ? nullptr : &out;
    };
    edit.get_effect_list=[](OBJECT_HANDLE,EFFECT_HANDLE*,int count) { return count; };
    expect(!single(),"possibly truncated effect list");

    // Only the live Previous Object input consumes its producer.
    SCENE_INFO scene{};
    EDIT_INFO info{};
    OBJECT_INFO object{};
    FILTER_PROC_VIDEO video{};
    video.object=&object;
    video.scene=&scene;
    video.edit=&edit;
    edit.info=&info;
    info.layer_max=17;
    object.handle=&chain;
    object.origin_frame=30;
    second={L"直前オブジェクト"};
    edit.get_object_flag=[](OBJECT_HANDLE,OBJECT_FLAG_TYPE) { return false; };
    edit.find_effect=[](OBJECT_HANDLE h,LPCWSTR name)->EFFECT_HANDLE {
        return h==&second && !std::wcscmp(name,second.name) ? &second : nullptr;
    };
    edit.find_object=[](int layer,int)->OBJECT_HANDLE { return layer==17 ? &second : nullptr; };
    video.get_image_object=[](int,double)->OBJECT_HANDLE { return nullptr; };
    expect(!mesh3d::needs_host_clip(&video),"do not conflate the next clip with an active reader");
    video.get_image_object=[](int layer,double)->OBJECT_HANDLE { return layer==17 ? &second : nullptr; };
    second.enabled=false;
    expect(!mesh3d::needs_host_clip(&video),"disabled reader");
    second.enabled=true;
    edit.find_object=nullptr;
    expect(mesh3d::needs_host_clip(&video),"capture for next live media input");
    edit.get_layer_enable=[](int layer) { return layer!=17; };
    expect(!mesh3d::needs_host_clip(&video),"disabled reader layer");
    edit.info=nullptr;
    edit.get_layer_enable=nullptr;
    mesh3d::remember_clip_extent(info);
    expect(mesh3d::needs_host_clip(&video),"reader beyond eight layers during export");
    ++scene.id;
    expect(!mesh3d::needs_host_clip(&video),"do not reuse another scene's extent");

    static Effect owner{control,"2"};
    static OBJECT_IMAGE_PARAM planes[3]{};
    edit.find_effect=[](OBJECT_HANDLE h,LPCWSTR name)->EFFECT_HANDLE {
        if (h==&owner && !std::wcscmp(name,control)) return &owner;
        return std::wcscmp(name,standard) ? nullptr : &out;
    };
    edit.get_effect_list=[](OBJECT_HANDLE,EFFECT_HANDLE* items,int count) {
        if (count<2) return 0;
        items[0]=&in;
        items[1]=&out;
        return 2;
    };
    edit.get_object_flag=[](OBJECT_HANDLE,OBJECT_FLAG_TYPE flag) { return flag==OBJECT_FLAG_TYPE::ENABLE_GROUP; };
    edit.get_object_layer_frame=[](OBJECT_HANDLE h) {
        return OBJECT_LAYER_FRAME{h==&owner ? 1 : h==planes ? 2 : 3,0,10};
    };
    video.get_image_object=[](int layer,double)->OBJECT_HANDLE {
        return layer==2 || layer==3 ? &planes[layer-2] : nullptr;
    };
    video.get_output_image_param=[](OBJECT_HANDLE h,double,OBJECT_IMAGE_PARAM* pose,int) {
        *pose=*static_cast<OBJECT_IMAGE_PARAM*>(h);
        return true;
    };
    bool cutout=false;
    auto parallel=[&]{return parallel_group_planes(video,&owner,cutout);};
    expect(parallel(),"split coplanar group uses the timeline layer key");
    planes[0].alpha=planes[1].alpha=.6f;
    expect(parallel() && !cutout,"transparent group preserves stable order");
    planes[0].alpha=1.f;
    expect(parallel() && cutout,"opaque coplanar split uses camera coverage");
    planes[1].z=-42;
    expect(parallel() && !cutout,"separate parallel grouped planes");
    planes[1].rx=5;
    expect(!parallel(),"potential camera intersection");
    owner.value="1";
    expect(parallel(),"unrelated planes below a bounded group");
    for (auto value:{"","0","2,3","65536","-1"}) {
        owner.value=value;
        expect(!parallel(),"unbounded or animated grouped camera range");
    }
    std::printf("Scene eligibility: %d failure(s)\n",failures);
    return failures ? 1 : 0;
}
