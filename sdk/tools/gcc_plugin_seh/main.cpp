/*
 * PROJECT:     ReactOS SDK
 * LICENSE:     BSD Zero Clause License (https://spdx.org/licenses/0BSD)
 * PURPOSE:     Helper pragma implementation for pseh library (amd64)
 * COPYRIGHT:   Copyright 2021 Jérôme Gardou
 *              Copyright 2024 Timo Kreuzer <timo.kreuzer@reactos.org>
 */

#include <gcc-plugin.h>
#include <plugin-version.h>
#include <backend.h>
#include <function.h>
#include <tree.h>
#include <rtl.h>
#include <cfghooks.h>
#include <cfgrtl.h>
#include <gimple.h>
#include <gimple-iterator.h>
#include <gimple-expr.h>
#include <tree-pass.h>
#include <context.h>
#include <c-family/c-pragma.h>
#include <c-family/c-common.h>

#include <iostream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cstdio>
#include <cstring>

#if 0 // To enable tracing
#define trace(...) fprintf(stderr, __VA_ARGS__)
#else
#define trace(...)
#endif

#define is_alpha(c) (((c)>64 && (c)<91) || ((c)>96 && (c)<123))

#if defined(_WIN32) || defined(WIN32)
#define VISIBLE __declspec(dllexport)
#else
#define VISIBLE __attribute__((__visibility__("default")))
#endif

#define UNUSED __attribute__((__unused__))

int
VISIBLE
plugin_is_GPL_compatible = 1;

constexpr size_t k_header_statement_max_size = 20000;

struct seh_handler
{
    bool is_except;
    unsigned int line;
};

struct seh_function
{
    bool unwind;
    bool except;
    tree asm_header_text;
    tree asm_header;
    size_t count;
    std::vector<seh_handler> handlers;

    seh_function(struct function* fun)
        : unwind(false)
        , except(false)
        , count(0)
    {
        /* Reserve space for our header statement */
#if 0 // FIXME: crashes on older GCC
        asm_header_text = build_string(k_header_statement_max_size, "");
#else
        char buf[k_header_statement_max_size];
        memset(buf, 0, sizeof(buf));
        asm_header_text = build_string(sizeof(buf), buf);
#endif
        asm_header = build_stmt(fun->function_start_locus, ASM_EXPR, asm_header_text, NULL_TREE, NULL_TREE, NULL_TREE, NULL_TREE);
        ASM_VOLATILE_P(asm_header) = 1;
        add_stmt(asm_header);
    }
};

static std::unordered_map<struct function*, struct seh_function*> func_seh_map = {};

static
struct seh_function*
get_seh_function()
{
    auto search = func_seh_map.find(cfun);
    if (search != func_seh_map.end())
        return search->second;

    auto seh_fun = new seh_function(cfun);
    func_seh_map.insert({cfun, seh_fun});

    return seh_fun;
}

/*
 * SEH handlerdata is emitted per source function by this plugin.
 * If such a function gets inlined, GCC concatenates multiple handlerdata
 * blocks in the caller's xdata. __C_specific_handler expects one block.
 * Prevent inlining/cloning at the producer side to keep one canonical block.
 */
static
void
mark_seh_function_noinline(void)
{
    tree fndecl = current_function_decl;

    if (fndecl == NULL_TREE)
        return;

    DECL_UNINLINABLE(fndecl) = 1;
    DECL_DECLARED_INLINE_P(fndecl) = 0;
}

/*
 * The scope table describes each tried code with one address range, so it has to
 * be contiguous and must not be shared with the code outside of it.
 * Turn off the passes that merge identical blocks from different places (a call
 * to ExRaiseAccessViolation in two tried codes, for instance) and the one that
 * moves the unlikely blocks to another section. pass_seh_layout does the rest.
 */
static
void
keep_tried_code_apart(void)
{
    tree fndecl = current_function_decl;

    if (fndecl == NULL_TREE)
        return;

    auto crossjumping = flag_crossjumping;
    auto tree_tail_merge = flag_tree_tail_merge;
    auto reorder_blocks_and_partition = flag_reorder_blocks_and_partition;

    flag_crossjumping = 0;
    flag_tree_tail_merge = 0;
    flag_reorder_blocks_and_partition = 0;

#if GCCPLUGIN_VERSION_MAJOR >= 11
    DECL_FUNCTION_SPECIFIC_OPTIMIZATION(fndecl) = build_optimization_node(&global_options, &global_options_set);
#else
    DECL_FUNCTION_SPECIFIC_OPTIMIZATION(fndecl) = build_optimization_node(&global_options);
#endif

    flag_crossjumping = crossjumping;
    flag_tree_tail_merge = tree_tail_merge;
    flag_reorder_blocks_and_partition = reorder_blocks_and_partition;
}

static
void
handle_seh_pragma(cpp_reader* UNUSED parser)
{
    tree x, arg, line;
    std::stringstream label_decl;
    bool is_except;

    if (!cfun)
    {
        error("%<#pragma REACTOS seh%> is not allowed outside functions");
        return;
    }

    if ((pragma_lex(&x) != CPP_OPEN_PAREN) ||
        (pragma_lex(&arg) != CPP_NAME) || // except or finally
        (pragma_lex(&x) != CPP_COMMA) ||
        (pragma_lex(&line) != CPP_NUMBER) || // Line number
        (pragma_lex(&x) != CPP_CLOSE_PAREN) ||
        (pragma_lex(&x) != CPP_EOF)
        )
    {
        error("%<#pragma REACTOS seh%> needs two parameters%>");
        return;
    }

    trace(stderr, "Pragma: %s, %u\n", IDENTIFIER_POINTER(arg), TREE_INT_CST_LOW(line));

    const char* op = IDENTIFIER_POINTER(arg);

    seh_function* seh_fun = get_seh_function();
    if (strcmp(op, "__seh$$except") == 0)
    {
        is_except = true;
        seh_fun->except = true;
    }
    else if (strcmp(op, "__seh$$finally") == 0)
    {
        is_except = false;
        seh_fun->unwind = true;
    }
    else
    {
        error("Wrong argument for %<#pragma REACTOS seh%>. Expected \"except\" or \"finally\"");
        return;
    }
    seh_fun->count++;

    seh_fun->handlers.push_back({is_except, (unsigned int)TREE_INT_CST_LOW(line)});

    /* Make sure we use a frame pointer. REACTOS' PSEH depends on this */
    cfun->machine->accesses_prev_frame = 1;

    /* Keep handlerdata generation canonical: one SEH block per function. */
    mark_seh_function_noinline();

    if (seh_fun->count == 1)
        keep_tried_code_apart();
}

static
void
finish_seh_function(void* event_data, void* UNUSED user_data)
{
    tree fndef = (tree)event_data;
    struct function* fun = DECL_STRUCT_FUNCTION(fndef);

    auto search = func_seh_map.find(fun);
    if (search == func_seh_map.end())
        return;

    /* Get our SEH details and remove us from the map */
    seh_function* seh_fun = search->second;
    func_seh_map.erase(search);

    if (DECL_FUNCTION_PERSONALITY(fndef) != nullptr)
    {
        error("Function %s has a personality. Are you mixing SEH with C++ exceptions ?",
              IDENTIFIER_POINTER(fndef));
        return;
    }

    /* Update asm statement */
    std::stringstream asm_str;
    asm_str << ".seh_handler __C_specific_handler";
    if (seh_fun->unwind)
        asm_str << ", @unwind";
    if (seh_fun->except)
        asm_str << ", @except";
    asm_str << "\n";
    asm_str << "\t.seh_handlerdata\n";
    asm_str << "\t.long " << seh_fun->count << "\n";

    for (auto& handler : seh_fun->handlers)
    {
        asm_str << "\n\t.rva " << "__seh2$$begin_try__" << handler.line; /* Begin of tried code */
        asm_str << "\n\t.rva " << "__seh2$$end_try__" << handler.line; /* End of tried code */
        asm_str << "\n\t.rva " << "__seh2$$filter__" << handler.line; /* Filter function */
        if (handler.is_except)
            asm_str << "\n\t.rva " << "__seh2$$begin_except__" << handler.line; /* Called on except */
        else
            asm_str << "\n\t.long 0"; /* No unwind handler */
    }
    asm_str << "\n\t.seh_code\n";

    strncpy(const_cast<char*>(TREE_STRING_POINTER(seh_fun->asm_header_text)),
            asm_str.str().c_str(),
            TREE_STRING_LENGTH(seh_fun->asm_header_text));

    trace(stderr, "ASM: %s\n", asm_str.str().c_str());

    delete seh_fun;
}

/*
 * Takes the jumps that leave a tried code through its end.
 *
 * A return, a goto, a break or a continue in a tried code has to run the finally
 * block before it goes on, but GCC sees nothing in the way and jumps over it.
 * Each of them writes down where it was going to and ends the tried code. The
 * finally block runs in line, with the values that the tried code left, and
 * _SEH2_END sends the function where it was going to. This also applies to the
 * scopes with a handler: what comes after the jump is not in the tried code, and
 * pass_seh_layout could not tell.
 */
struct seh_region
{
    gimple* begin;      /* __seh2$$begin_try__ label */
    gimple* end;        /* __seh2$$end_try__ label */
    gimple* abnormal;   /* Assignment of __seh2$$abnormal_termination__ */
    gimple* exits;      /* __seh2$$exits__ label */
};

static
bool
has_name(tree decl, const char* name)
{
    return (DECL_NAME(decl) != NULL_TREE) && (strcmp(IDENTIFIER_POINTER(DECL_NAME(decl)), name) == 0);
}

static
gimple_stmt_iterator
find_stmt(gimple_seq* seq, gimple* stmt)
{
    gimple_stmt_iterator gsi = gsi_start(*seq);

    while (gsi_stmt(gsi) != stmt)
        gsi_next(&gsi);

    return gsi;
}

/* The cleanups and the C++ handlers have their own lists of statements */
static
std::vector<gimple_seq*>
nested_stmts(gimple* stmt)
{
    switch (gimple_code(stmt))
    {
        case GIMPLE_TRY:
            return {gimple_try_eval_ptr(stmt), gimple_try_cleanup_ptr(stmt)};
        case GIMPLE_CATCH:
            return {gimple_catch_handler_ptr(as_a<gcatch*>(stmt))};
        default:
            return {};
    }
}

/* The scopes are nested, so the inner ones are complete before the outer ones */
static
std::vector<seh_region>
find_seh_regions(gimple_seq* seq)
{
    std::vector<seh_region> regions, open;

    for (gimple_stmt_iterator gsi = gsi_start(*seq); !gsi_end_p(gsi); gsi_next(&gsi))
    {
        gimple* stmt = gsi_stmt(gsi);

        if (glabel* label_stmt = dyn_cast<glabel*>(stmt))
        {
            tree label = gimple_label_label(label_stmt);

            if (has_name(label, "__seh2$$begin_try__"))
            {
                open.push_back({stmt, nullptr, nullptr, nullptr});
            }
            else if (!open.empty() && has_name(label, "__seh2$$end_try__"))
            {
                open.back().end = stmt;
            }
            else if (!open.empty() && has_name(label, "__seh2$$exits__"))
            {
                gcc_assert(open.back().end != nullptr);
                open.back().exits = stmt;
                regions.push_back(open.back());
                open.pop_back();
            }
        }
        else if (!open.empty() && is_gimple_assign(stmt))
        {
            tree lhs = gimple_assign_lhs(stmt);

            if (VAR_P(lhs) && has_name(lhs, "__seh2$$abnormal_termination__"))
                open.back().abnormal = stmt;
        }
    }
    gcc_assert(open.empty());

    return regions;
}

/* Calls FUNC for the statements from GSI up to END, and for the nested ones */
template<typename T>
static
void
walk_stmts(gimple_stmt_iterator gsi, gimple* end, T& func)
{
    for (; !gsi_end_p(gsi) && (gsi_stmt(gsi) != end); gsi_next(&gsi))
    {
        gimple* stmt = gsi_stmt(gsi);

        func(stmt);
        for (gimple_seq* nested : nested_stmts(stmt))
            walk_stmts(gsi_start(*nested), nullptr, func);
    }
}

struct seh_exit
{
    tree target;    /* Where the jump was going to */
    tree label;     /* Where it goes now */
};

/* Redirects the jumps to the labels that are not in the tried code */
struct seh_exit_finder
{
    std::unordered_set<tree> inside;
    std::vector<seh_exit> exits;

    tree redirect(tree target)
    {
        if ((target == NULL_TREE) || (TREE_CODE(target) != LABEL_DECL) || inside.count(target))
            return target;

        for (auto& exit : exits)
        {
            if (exit.target == target)
                return exit.label;
        }

        exits.push_back({target, create_artificial_label(UNKNOWN_LOCATION)});
        return exits.back().label;
    }

    void operator()(gimple* stmt)
    {
        switch (gimple_code(stmt))
        {
            case GIMPLE_GOTO:
            {
                ggoto* goto_stmt = as_a<ggoto*>(stmt);
                gimple_goto_set_dest(goto_stmt, redirect(gimple_goto_dest(goto_stmt)));
                break;
            }

            case GIMPLE_COND:
            {
                gcond* cond_stmt = as_a<gcond*>(stmt);
                gimple_cond_set_true_label(cond_stmt, redirect(gimple_cond_true_label(cond_stmt)));
                gimple_cond_set_false_label(cond_stmt, redirect(gimple_cond_false_label(cond_stmt)));
                break;
            }

            case GIMPLE_SWITCH:
            {
                gswitch* switch_stmt = as_a<gswitch*>(stmt);
                for (unsigned i = 0; i < gimple_switch_num_labels(switch_stmt); i++)
                {
                    tree label = gimple_switch_label(switch_stmt, i);
                    CASE_LABEL(label) = redirect(CASE_LABEL(label));
                }
                break;
            }

            case GIMPLE_ASM:
            {
                gasm* asm_stmt = as_a<gasm*>(stmt);
                for (unsigned i = 0; i < gimple_asm_nlabels(asm_stmt); i++)
                {
                    tree label = gimple_asm_label_op(asm_stmt, i);
                    TREE_VALUE(label) = redirect(TREE_VALUE(label));
                }
                break;
            }

            default:
                break;
        }
    }
};

static
tree
create_local(function* fun, tree type)
{
    tree var = create_tmp_var_raw(type, "seh_exit");

    DECL_CONTEXT(var) = fun->decl;
    if (TYPE_VOLATILE(type))
    {
        TREE_THIS_VOLATILE(var) = 1;
        TREE_SIDE_EFFECTS(var) = 1;
    }
    add_local_decl(fun, var);

    return var;
}

static
void
lower_seh_exits(function* fun, gimple_seq* seq)
{
    for (auto& region : find_seh_regions(seq))
    {
        seh_exit_finder finder;
        auto add_label = [&finder](gimple* stmt)
        {
            if (glabel* label_stmt = dyn_cast<glabel*>(stmt))
                finder.inside.insert(gimple_label_label(label_stmt));
        };

        walk_stmts(find_stmt(seq, region.begin), region.end, add_label);
        walk_stmts(find_stmt(seq, region.begin), region.end, finder);
        if (finder.exits.empty())
            continue;

        /* An exception does not change it: it is volatile so that GCC does not
           move the assignment before a call that may raise one */
        tree number = create_local(fun, build_qualified_type(integer_type_node, TYPE_QUAL_VOLATILE));
        tree end_label = gimple_label_label(as_a<glabel*>(region.end));

        gimple_stmt_iterator gsi = find_stmt(seq, region.begin);
        gsi_insert_before(&gsi, gimple_build_assign(number, integer_zero_node), GSI_SAME_STMT);

        gsi = find_stmt(seq, region.end);
        gsi_insert_before(&gsi, gimple_build_goto(end_label), GSI_SAME_STMT);
        for (size_t i = 0; i < finder.exits.size(); i++)
        {
            gsi_insert_before(&gsi, gimple_build_label(finder.exits[i].label), GSI_SAME_STMT);
            gsi_insert_before(&gsi, gimple_build_assign(number, build_int_cst(integer_type_node, i + 1)), GSI_SAME_STMT);
            gsi_insert_before(&gsi, gimple_build_goto(end_label), GSI_SAME_STMT);
        }

        /* This is an abnormal termination, though not an exception */
        if (region.abnormal != nullptr)
        {
            tree abnormal = gimple_assign_lhs(region.abnormal);
            tree value = create_local(fun, integer_type_node);

            gsi = find_stmt(seq, region.abnormal);
            gsi_insert_after(&gsi, gimple_build_assign(value, number), GSI_NEW_STMT);
            gsi_insert_after(&gsi, gimple_build_assign(value, MIN_EXPR, value, integer_one_node), GSI_NEW_STMT);
            gsi_insert_after(&gsi, gimple_build_assign(abnormal, BIT_IOR_EXPR, abnormal, value), GSI_NEW_STMT);
        }

        tree value = create_local(fun, integer_type_node);

        gsi = find_stmt(seq, region.exits);
        gsi_insert_after(&gsi, gimple_build_assign(value, number), GSI_NEW_STMT);
        for (size_t i = 0; i < finder.exits.size(); i++)
        {
            tree next = create_artificial_label(UNKNOWN_LOCATION);

            gsi_insert_after(&gsi,
                             gimple_build_cond(EQ_EXPR,
                                               value,
                                               build_int_cst(integer_type_node, i + 1),
                                               finder.exits[i].target,
                                               next),
                             GSI_NEW_STMT);
            gsi_insert_after(&gsi, gimple_build_label(next), GSI_NEW_STMT);
        }
    }

    for (gimple_stmt_iterator gsi = gsi_start(*seq); !gsi_end_p(gsi); gsi_next(&gsi))
    {
        for (gimple_seq* nested : nested_stmts(gsi_stmt(gsi)))
            lower_seh_exits(fun, nested);
    }
}

static const pass_data pass_data_seh_exits =
{
    GIMPLE_PASS,
    "seh_exits",
    OPTGROUP_NONE,
    TV_NONE,
    0, /* properties_required */
    0, /* properties_provided */
    0, /* properties_destroyed */
    0, /* todo_flags_start */
    0, /* todo_flags_finish */
};

class pass_seh_exits : public gimple_opt_pass
{
public:
    pass_seh_exits(gcc::context* ctxt)
        : gimple_opt_pass(pass_data_seh_exits, ctxt)
    {
    }

    unsigned int execute(function* fun) override
    {
        gimple_seq body = gimple_body(fun->decl);

        lower_seh_exits(fun, &body);
        gimple_set_body(fun->decl, body);

        return 0;
    }
};

/*
 * Puts the blocks of each tried code next to each other.
 *
 * GCC knows nothing about our scopes. It moves the blocks that it deems unlikely,
 * like the calls to the functions that raise an exception, and the ones that jump
 * threading duplicates to the end of the function. An exception raised there would
 * be outside of the range [__seh2$$begin_try__, __seh2$$end_try__] and never reach
 * its handler. Nothing moves the blocks after this pass.
 */
struct seh_scope
{
    basic_block begin;          /* Block of the __seh2$$begin_try__ label */
    basic_block end;            /* Block of the __seh2$$end_try__ label */
    std::vector<bool> tried;    /* Blocks of the tried code, by index */
    size_t size;                /* Number of blocks of the tried code */
    bool placed;
};

/* Marks the blocks that can be reached from START without going through STOP */
static
void
mark_reachable(std::vector<bool>& reached, basic_block start, basic_block stop)
{
    std::vector<basic_block> pending;

    if ((start == stop) || reached[start->index])
        return;

    reached[start->index] = true;
    pending.push_back(start);
    while (!pending.empty())
    {
        basic_block bb = pending.back();
        edge e;
        edge_iterator ei;

        pending.pop_back();
        FOR_EACH_EDGE(e, ei, bb->succs)
        {
            if ((e->dest != stop) && !reached[e->dest->index])
            {
                reached[e->dest->index] = true;
                pending.push_back(e->dest);
            }
        }
    }
}

/* Finds the asm goto that _SEH3$_EMIT_DEFS_AND_PRAGMA emits for each scope */
static
std::vector<seh_scope>
find_seh_scopes(function* fun)
{
    std::vector<seh_scope> scopes;
    basic_block bb;

    FOR_EACH_BB_FN(bb, fun)
    {
        rtx_insn* insn = BB_END(bb);
        if (!JUMP_P(insn))
            continue;

        rtx op = extract_asm_operands(PATTERN(insn));
        if ((op == NULL_RTX) || (ASM_OPERANDS_LABEL_LENGTH(op) < 2) ||
            (strstr(ASM_OPERANDS_TEMPLATE(op), "__seh2$$begin_try__") == NULL))
        {
            continue;
        }

        seh_scope scope;
        scope.begin = BLOCK_FOR_INSN(XEXP(ASM_OPERANDS_LABEL(op, 0), 0));
        scope.end = BLOCK_FOR_INSN(XEXP(ASM_OPERANDS_LABEL(op, 1), 0));
        scope.size = 0;
        scope.placed = false;

        /* The tried code can only be entered through its beginning */
        std::vector<bool> outside(last_basic_block_for_fn(fun));
        mark_reachable(outside, ENTRY_BLOCK_PTR_FOR_FN(fun), scope.begin);
        mark_reachable(outside, scope.end, scope.begin);

        scope.tried.resize(last_basic_block_for_fn(fun));
        mark_reachable(scope.tried, scope.begin, scope.end);
        scope.tried[EXIT_BLOCK] = false;
        for (size_t i = 0; i < scope.tried.size(); i++)
        {
            if (outside[i])
                scope.tried[i] = false;
            if (scope.tried[i])
                scope.size++;
        }

        if (scope.tried[scope.begin->index])
            scopes.push_back(scope);
    }

    return scopes;
}

static
void
place_blocks(
    std::vector<basic_block>& order,
    std::vector<bool>& placed,
    std::vector<seh_scope>& scopes,
    const seh_scope* outer,
    function* fun)
{
    basic_block bb;

    FOR_EACH_BB_FN(bb, fun)
    {
        if (placed[bb->index] || ((outer != nullptr) && !outer->tried[bb->index]))
            continue;

        /* Look for the outermost scope that the block belongs to at this level.
           The end label goes right after the tried code, wherever it was. */
        seh_scope* inner = nullptr;
        for (auto& scope : scopes)
        {
            if (!scope.placed && !placed[scope.begin->index] &&
                (scope.tried[bb->index] || (scope.end == bb)) &&
                ((inner == nullptr) || (scope.size > inner->size)))
            {
                inner = &scope;
            }
        }

        if (inner == nullptr)
        {
            placed[bb->index] = true;
            order.push_back(bb);
            continue;
        }

        inner->placed = true;
        placed[inner->begin->index] = true;
        order.push_back(inner->begin);
        place_blocks(order, placed, scopes, inner, fun);
        if (!placed[inner->end->index])
        {
            placed[inner->end->index] = true;
            order.push_back(inner->end);
        }
    }
}

static const pass_data pass_data_seh_layout =
{
    RTL_PASS,
    "seh_layout",
    OPTGROUP_NONE,
    TV_NONE,
    0, /* properties_required */
    0, /* properties_provided */
    0, /* properties_destroyed */
    0, /* todo_flags_start */
    0, /* todo_flags_finish */
};

class pass_seh_layout : public rtl_opt_pass
{
public:
    pass_seh_layout(gcc::context* ctxt)
        : rtl_opt_pass(pass_data_seh_layout, ctxt)
    {
    }

    unsigned int execute(function* fun) override
    {
        if (find_seh_scopes(fun).empty())
            return 0;

        /* This can remove blocks, so the scopes have to be looked up again */
        cfg_layout_initialize(0);

        std::vector<seh_scope> scopes = find_seh_scopes(fun);
        std::vector<bool> placed(last_basic_block_for_fn(fun));
        std::vector<basic_block> order;

        place_blocks(order, placed, scopes, nullptr, fun);

        for (size_t i = 0; i < order.size(); i++)
            order[i]->aux = (i + 1 < order.size()) ? order[i + 1] : NULL;

        cfg_layout_finalize();

        for (auto& scope : find_seh_scopes(fun))
        {
            basic_block bb = scope.begin;
            for (size_t i = 0; i < scope.size; i++)
            {
                if (!scope.tried[bb->index])
                    break;
                bb = bb->next_bb;
            }
            if (bb != scope.end)
                warning(0, "the code of a tried block is not contiguous");
        }

        return 0;
    }
};

static
void
register_seh_pragmas(void* UNUSED event_data, void* UNUSED user_data)
{
    c_register_pragma("REACTOS", "seh", handle_seh_pragma);
}

/* Return 0 on success or error code on failure */
extern "C"
VISIBLE
int plugin_init(struct plugin_name_args   *info,  /* Argument infor */
                struct plugin_gcc_version *version)   /* Version of GCC */
{
    if (!plugin_default_version_check (version, &gcc_version))
    {
        std::cerr << "This GCC plugin is for version " << GCCPLUGIN_VERSION_MAJOR << "." << GCCPLUGIN_VERSION_MINOR << "\n";
        return 1;
    }

    /* The returns are jumps and the scopes are gone, but there is no CFG yet */
    struct register_pass_info exits_info;
    exits_info.pass = new pass_seh_exits(g);
    exits_info.reference_pass_name = "lower";
    exits_info.ref_pass_instance_number = 1;
    exits_info.pos_op = PASS_POS_INSERT_AFTER;

    struct register_pass_info layout_info;
    layout_info.pass = new pass_seh_layout(g);
    layout_info.reference_pass_name = "bbro";
    layout_info.ref_pass_instance_number = 1;
    layout_info.pos_op = PASS_POS_INSERT_AFTER;

    register_callback(info->base_name, PLUGIN_PASS_MANAGER_SETUP, NULL, &exits_info);
    register_callback(info->base_name, PLUGIN_PASS_MANAGER_SETUP, NULL, &layout_info);
    register_callback(info->base_name, PLUGIN_PRAGMAS, register_seh_pragmas, NULL);
    register_callback(info->base_name, PLUGIN_FINISH_PARSE_FUNCTION, finish_seh_function, NULL);

    return 0;
}
