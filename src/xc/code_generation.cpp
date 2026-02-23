#include "code_generation.h"

#include <filesystem>
#include <map>
#include <stack>

#include <llvm/IR/Module.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Value.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Type.h>

struct x::code_generation::private_p
{
	std::shared_ptr<x::symbol_table> table;
	std::shared_ptr<llvm::Module> module;
	std::shared_ptr<llvm::LLVMContext> context;
	std::shared_ptr<llvm::IRBuilder<>> builder;
	std::deque<llvm::Function *> function_stack;
	std::deque<llvm::BasicBlock *> block_stack;
};

x::code_generation::code_generation()
	: _p(new private_p())
{
}

x::code_generation::~code_generation()
{
	delete _p;
}

std::shared_ptr<llvm::Module> x::code_generation::generate(const std::shared_ptr<x::program_node> &ast, const std::shared_ptr<x::symbol_table> &table, const std::shared_ptr<llvm::LLVMContext> &context)
{
	std::filesystem::path path(ast->path);

	_p->table = table;
	_p->context = context;

	_p->builder = std::make_shared<llvm::IRBuilder<>>(*_p->context);
	_p->module = std::make_shared<llvm::Module>(path.filename().string(), *_p->context);

	ast->accept(*this);

	return _p->module;
}
