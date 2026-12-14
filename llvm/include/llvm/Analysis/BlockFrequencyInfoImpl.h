//==- BlockFrequencyInfoImpl.h - Block Frequency Implementation --*- C++ -*-==//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Shared implementation of BlockFrequency for IR and Machine Instructions.
// See the documentation below for BlockFrequencyInfoImpl for details.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_ANALYSIS_BLOCKFREQUENCYINFOIMPL_H
#define LLVM_ANALYSIS_BLOCKFREQUENCYINFOIMPL_H

#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/GenericCycleInfo.h"
#include "llvm/ADT/GraphTraits.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/SparseBitVector.h"
#include "llvm/ADT/Twine.h"
#include "llvm/ADT/iterator_range.h"
#include "llvm/ADT/simple_ilist.h"
#include "llvm/Analysis/BlockFrequencyInfo.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/ValueHandle.h"
#include "llvm/Support/BlockFrequency.h"
#include "llvm/Support/Allocator.h"
#include "llvm/Support/BranchProbability.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/Format.h"
#include "llvm/Support/ScaledNumber.h"
#include "llvm/Support/raw_ostream.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <queue>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace llvm {

class BranchProbabilityInfo;
class CycleInfo;
class Function;
class MachineBasicBlock;
class MachineBranchProbabilityInfo;
class MachineCycleInfo;
class MachineFunction;

namespace bfi_detail {

struct IrreducibleGraph;

/// Mass of a block.
///
/// This class implements a sort of fixed-point fraction always between 0.0 and
/// 1.0.  getMass() == std::numeric_limits<uint64_t>::max() indicates a value of
/// 1.0.
///
/// Masses can be added and subtracted.  Simple saturation arithmetic is used,
/// so arithmetic operations never overflow or underflow.
///
/// Masses can be multiplied.  Multiplication treats full mass as 1.0 and uses
/// an inexpensive floating-point algorithm that's off-by-one (almost, but not
/// quite, maximum precision).
///
/// Masses can be scaled by \a BranchProbability at maximum precision.
class BlockMass {
  uint64_t Mass = 0;

public:
  BlockMass() = default;
  explicit BlockMass(uint64_t Mass) : Mass(Mass) {}

  static BlockMass getEmpty() { return BlockMass(); }

  static BlockMass getFull() {
    return BlockMass(std::numeric_limits<uint64_t>::max());
  }

  uint64_t getMass() const { return Mass; }

  bool isFull() const { return Mass == std::numeric_limits<uint64_t>::max(); }
  bool isEmpty() const { return !Mass; }

  bool operator!() const { return isEmpty(); }

  /// Add another mass.
  ///
  /// Adds another mass, saturating at \a isFull() rather than overflowing.
  BlockMass &operator+=(BlockMass X) {
    uint64_t Sum = Mass + X.Mass;
    Mass = Sum < Mass ? std::numeric_limits<uint64_t>::max() : Sum;
    return *this;
  }

  /// Subtract another mass.
  ///
  /// Subtracts another mass, saturating at \a isEmpty() rather than
  /// undeflowing.
  BlockMass &operator-=(BlockMass X) {
    uint64_t Diff = Mass - X.Mass;
    Mass = Diff > Mass ? 0 : Diff;
    return *this;
  }

  BlockMass &operator*=(BranchProbability P) {
    Mass = P.scale(Mass);
    return *this;
  }

  bool operator==(BlockMass X) const { return Mass == X.Mass; }
  bool operator!=(BlockMass X) const { return Mass != X.Mass; }
  bool operator<=(BlockMass X) const { return Mass <= X.Mass; }
  bool operator>=(BlockMass X) const { return Mass >= X.Mass; }
  bool operator<(BlockMass X) const { return Mass < X.Mass; }
  bool operator>(BlockMass X) const { return Mass > X.Mass; }

  /// Convert to scaled number.
  ///
  /// Convert to \a ScaledNumber.  \a isFull() gives 1.0, while \a isEmpty()
  /// gives slightly above 0.0.
  LLVM_ABI ScaledNumber<uint64_t> toScaled() const;
};

inline BlockMass operator+(BlockMass L, BlockMass R) {
  return BlockMass(L) += R;
}
inline BlockMass operator-(BlockMass L, BlockMass R) {
  return BlockMass(L) -= R;
}
inline BlockMass operator*(BlockMass L, BranchProbability R) {
  return BlockMass(L) *= R;
}
inline BlockMass operator*(BranchProbability L, BlockMass R) {
  return BlockMass(R) *= L;
}

} // end namespace bfi_detail

/// Base class for BlockFrequencyInfoImpl
///
/// BlockFrequencyInfoImplBase has supporting data structures and some
/// algorithms for BlockFrequencyInfoImplBase.  Only algorithms that depend on
/// the block type (or that call such algorithms) are skipped here.
///
/// Nevertheless, the majority of the overall algorithm documentation lives with
/// BlockFrequencyInfoImpl.  See there for details.
class LLVM_ABI BlockFrequencyInfoImplBase {
public:
  using Scaled64 = ScaledNumber<uint64_t>;
  using BlockMass = bfi_detail::BlockMass;

  /// Representative of a block.
  ///
  /// This is a simple wrapper around an index into the reverse-post-order
  /// traversal of the blocks.
  ///
  /// Unlike a block pointer, its order has meaning (location in the
  /// topological sort) and it's class is the same regardless of block type.
  struct BlockNode {
    using IndexType = uint32_t;

    IndexType Index;

    BlockNode() : Index(std::numeric_limits<uint32_t>::max()) {}
    BlockNode(IndexType Index) : Index(Index) {}

    bool operator==(const BlockNode &X) const { return Index == X.Index; }
    bool operator!=(const BlockNode &X) const { return Index != X.Index; }
    bool operator<=(const BlockNode &X) const { return Index <= X.Index; }
    bool operator>=(const BlockNode &X) const { return Index >= X.Index; }
    bool operator<(const BlockNode &X) const { return Index < X.Index; }
    bool operator>(const BlockNode &X) const { return Index > X.Index; }

    bool isValid() const { return Index <= getMaxIndex(); }

    static size_t getMaxIndex() {
       return std::numeric_limits<uint32_t>::max() - 1;
    }
  };

  /// Stats about a block itself.
  struct FrequencyData {
    Scaled64 Scaled;
    uint64_t Integer;
  };

  /// Data about a loop.
  ///
  /// Contains the data necessary to represent a loop as a pseudo-node once it's
  /// packaged.
  struct LoopData : ilist_node<LoopData> {
    using ExitMap = SmallVector<std::pair<BlockNode, BlockMass>, 4>;
    using NodeList = SmallVector<BlockNode, 4>;

    LoopData *Parent;        ///< The parent loop.
    bool IsPackaged = false; ///< Whether this has been packaged.
    // Has an irreducible SCC in its own nodes; sub-loops package theirs first.
    bool ContainsIrreducible = false;
    // A multi-entry SCC rather than a natural loop.
    bool IsIrreducible = false;
    ExitMap Exits;          ///< Successor edges (and weights).
    NodeList Nodes;         ///< Header and the members of the loop.
    BlockMass BackedgeMass; ///< Mass that circulates, not exits.
    BlockMass Mass;
    Scaled64 Scale;

    LoopData(LoopData *Parent, const BlockNode &Header)
        : Parent(Parent), Nodes(1, Header) {}

    /// An irreducible SCC.  Its entries are equivalent as far as the enclosing
    /// region is concerned, so the lowest-RPO member stands for the package
    /// and solveIrreducibleMass distributes mass among them all.
    LoopData(LoopData *Parent, NodeList &&Members)
        : Parent(Parent), IsIrreducible(true), Nodes(std::move(Members)) {}

    bool isHeader(const BlockNode &Node) const { return Node == Nodes[0]; }

    BlockNode getHeader() const { return Nodes[0]; }
    bool isIrreducible() const { return IsIrreducible; }

    NodeList::const_iterator members_begin() const { return Nodes.begin() + 1; }

    NodeList::const_iterator members_end() const { return Nodes.end(); }
    iterator_range<NodeList::const_iterator> members() const {
      return make_range(members_begin(), members_end());
    }
  };

  /// Index of loop information.
  struct WorkingData {
    BlockNode Node;           ///< This node.
    LoopData *Loop = nullptr; ///< The loop this block is inside.
    BlockMass Mass;           ///< Mass distribution from the entry block.

    WorkingData(const BlockNode &Node) : Node(Node) {}

    bool isLoopHeader() const { return Loop && Loop->isHeader(Node); }

    /// The innermost loop containing Node that Node does not head.
    ///
    /// A block can head several nested loops: an irreducible SCC's
    /// representative may also head a sub-loop.
    LoopData *getContainingLoop() const {
      LoopData *L = Loop;
      while (L && L->isHeader(Node))
        L = L->Parent;
      return L;
    }

    /// Resolve a node to its representative.
    ///
    /// Get the node currently representing Node, which could be a containing
    /// loop.
    ///
    /// This function should only be called when distributing mass.  As long as
    /// there are no irreducible edges to Node, then it will have complexity
    /// O(1) in this context.
    ///
    /// In general, the complexity is O(L), where L is the number of loop
    /// headers Node has been packaged into.  Since this method is called in
    /// the context of distributing mass, L will be the number of loop headers
    /// an early exit edge jumps out of.
    BlockNode getResolvedNode() const {
      auto *L = getPackagedLoop();
      return L ? L->getHeader() : Node;
    }

    /// The outermost loop containing Node that is currently packaged, if any.
    ///
    /// Packaging is transient state: this answers what represents Node at the
    /// level being processed, not where Node sits in the loop nest.
    LoopData *getPackagedLoop() const {
      if (!Loop || !Loop->IsPackaged)
        return nullptr;
      auto *L = Loop;
      while (L->Parent && L->Parent->IsPackaged)
        L = L->Parent;
      return L;
    }

    /// The mass slot for Node: its own, or that of the outermost packaged
    /// loop it heads.
    BlockMass &getMass() {
      BlockMass *M = &Mass;
      for (LoopData *L = Loop; L && L->IsPackaged && L->isHeader(Node);
           L = L->Parent)
        M = &L->Mass;
      return *M;
    }

    /// Has ContainingLoop been packaged up?
    bool isPackaged() const { return getResolvedNode() != Node; }

    /// Has Loop been packaged up?
    bool isAPackage() const { return isLoopHeader() && Loop->IsPackaged; }
  };

  /// Unscaled probability weight.
  ///
  /// Probability weight for an edge in the graph (including the
  /// successor/target node).
  ///
  /// All edges in the original function are 32-bit.  However, exit edges from
  /// loop packages are taken from 64-bit exit masses, so we need 64-bits of
  /// space in general.
  ///
  /// In addition to the raw weight amount, Weight stores the type of the edge
  /// in the current context (i.e., the context of the loop being processed).
  /// Is this a local edge within the loop, an exit from the loop, or a
  /// backedge to the loop header?
  struct Weight {
    enum DistType { Local, Exit, Backedge };
    DistType Type = Local;
    BlockNode TargetNode;
    uint64_t Amount = 0;

    Weight() = default;
    Weight(DistType Type, BlockNode TargetNode, uint64_t Amount)
        : Type(Type), TargetNode(TargetNode), Amount(Amount) {}
  };

  /// Distribution of unscaled probability weight.
  ///
  /// Distribution of unscaled probability weight to a set of successors.
  ///
  /// This class collates the successor edge weights for later processing.
  ///
  /// \a DidOverflow indicates whether \a Total did overflow while adding to
  /// the distribution.  It should never overflow twice.
  struct Distribution {
    using WeightList = SmallVector<Weight, 4>;

    WeightList Weights;       ///< Individual successor weights.
    uint64_t Total = 0;       ///< Sum of all weights.
    bool DidOverflow = false; ///< Whether \a Total did overflow.

    Distribution() = default;

    void addLocal(const BlockNode &Node, uint64_t Amount) {
      add(Node, Amount, Weight::Local);
    }

    void addExit(const BlockNode &Node, uint64_t Amount) {
      add(Node, Amount, Weight::Exit);
    }

    void addBackedge(const BlockNode &Node, uint64_t Amount) {
      add(Node, Amount, Weight::Backedge);
    }

    /// Normalize the distribution.
    ///
    /// Combines multiple edges to the same \a Weight::TargetNode and scales
    /// down so that \a Total fits into 32-bits.
    ///
    /// This is linear in the size of \a Weights.  For the vast majority of
    /// cases, adjacent edge weights are combined by sorting WeightList and
    /// combining adjacent weights.  However, for very large edge lists an
    /// auxiliary hash table is used.
    LLVM_ABI void normalize();

  private:
    LLVM_ABI void add(const BlockNode &Node, uint64_t Amount,
                      Weight::DistType Type);
  };

  /// Data about each block.  This is used downstream.
  std::vector<FrequencyData> Freqs;

  /// Whether each block is an irreducible loop header.
  /// This is used downstream.
  SparseBitVector<> IsIrrLoopHeader;

  /// Loop data: see initializeLoops().
  std::vector<WorkingData> Working;

  /// The loops, in the order the solver visits them, allocated from
  /// LoopAlloc and released together by clear().
  using LoopList = simple_ilist<LoopData>;
  LoopList Loops;
  SpecificBumpPtrAllocator<LoopData> LoopAlloc;

  /// Appends a loop headed by \p Header to Loops.
  LoopData &addLoop(LoopData *Parent, const BlockNode &Header) {
    LoopData *Loop = new (LoopAlloc.Allocate()) LoopData(Parent, Header);
    Loops.push_back(*Loop);
    return *Loop;
  }

  /// -check-bfi-unknown-block-queries of the function's context.
  bool CheckUnknownBlockQueries = false;

  /// Has an irreducible SCC outside every loop.
  bool TopContainsIrreducible = false;

  /// Virtual destructor.
  ///
  /// Need a virtual destructor to mask the compiler warning about
  /// getBlockName().
  virtual ~BlockFrequencyInfoImplBase() = default;

  /// Add all edges out of a packaged loop to the distribution.
  ///
  /// Adds all edges from LocalLoopHead to Dist.  Calls addToDist() to add each
  /// successor edge.
  void addLoopSuccessorsToDist(const LoopData *OuterLoop, LoopData &Loop,
                               Distribution &Dist);

  /// Add an edge to the distribution.
  ///
  /// Adds an edge to Succ to Dist.  If \c LoopHead.isValid(), then whether the
  /// edge is local/exit/backedge is in the context of LoopHead.  Otherwise,
  /// every edge should be a local edge (since all the loops are packaged up).
  void addToDist(Distribution &Dist, const LoopData *OuterLoop,
                 const BlockNode &Pred, const BlockNode &Succ, uint64_t Weight);

  /// Analyze irreducible SCCs.
  ///
  /// Separate irreducible SCCs from \c G, which is an explicit graph of \c
  /// OuterLoop (or the top-level function, if \c OuterLoop is \c nullptr).
  /// Insert them into \a Loops before \c Insert.
  ///
  /// \return the \c LoopData nodes representing the irreducible SCCs.
  iterator_range<LoopList::iterator>
  analyzeIrreducible(const bfi_detail::IrreducibleGraph &G, LoopData *OuterLoop,
                     LoopList::iterator Insert);

  /// Distribute mass according to a distribution.
  ///
  /// Distributes the mass in Source according to Dist.  If LoopHead.isValid(),
  /// backedges and exits are stored in its entry in Loops.
  ///
  /// Mass is distributed in parallel from two copies of the source mass.
  void distributeMass(const BlockNode &Source, LoopData *OuterLoop,
                      Distribution &Dist);

  /// Compute the loop scale for a loop.
  void computeLoopScale(LoopData &Loop);

  /// Package up a loop.
  void packageLoop(LoopData &Loop);

  /// Unwrap loops.
  void unwrapLoops();

  /// Finalize frequency metrics.
  ///
  /// Calculates final frequencies and cleans up no-longer-needed data
  /// structures.
  void finalizeMetrics();

  /// Clear all memory.
  void clear();

  virtual std::string getBlockName(const BlockNode &Node) const;

  virtual raw_ostream &print(raw_ostream &OS) const { return OS; }
  void dump() const { print(dbgs()); }

  Scaled64 getFloatingBlockFreq(const BlockNode &Node) const;

  BlockFrequency getBlockFreq(const BlockNode &Node) const;
  std::optional<uint64_t> getBlockProfileCount(const Function &F,
                                               const BlockNode &Node) const;
  std::optional<uint64_t> getProfileCountFromFreq(const Function &F,
                                                  BlockFrequency Freq) const;
  bool isIrrLoopHeader(const BlockNode &Node);

  void setBlockFreq(const BlockNode &Node, BlockFrequency Freq);

  BlockFrequency getEntryFreq() const {
    assert(!Freqs.empty());
    return BlockFrequency(Freqs[0].Integer);
  }
};

namespace bfi_detail {

template <class BlockT> struct TypeMap {};
template <> struct TypeMap<BasicBlock> {
  using BlockT = BasicBlock;
  using FunctionT = Function;
  using BranchProbabilityInfoT = BranchProbabilityInfo;
  using CycleInfoT = CycleInfo;
};
template <> struct TypeMap<MachineBasicBlock> {
  using BlockT = MachineBasicBlock;
  using FunctionT = MachineFunction;
  using BranchProbabilityInfoT = MachineBranchProbabilityInfo;
  using CycleInfoT = MachineCycleInfo;
};

/// Get the name of a MachineBasicBlock.
///
/// Get the name of a MachineBasicBlock.  It's templated so that including from
/// CodeGen is unnecessary (that would be a layering issue).
///
/// This is used mainly for debug output.  The name is similar to
/// MachineBasicBlock::getFullName(), but skips the name of the function.
template <class BlockT> std::string getBlockName(const BlockT *BB) {
  assert(BB && "Unexpected nullptr");
  auto MachineName = "BB" + Twine(BB->getNumber());
  if (BB->getBasicBlock())
    return (MachineName + "[" + BB->getName() + "]").str();
  return MachineName.str();
}
/// Get the name of a BasicBlock.
template <> inline std::string getBlockName(const BasicBlock *BB) {
  assert(BB && "Unexpected nullptr");
  return BB->getName().str();
}

/// Graph of irreducible control flow.
///
/// This graph is used for determining the SCCs in a loop (or top-level
/// function) that has irreducible control flow.
///
/// During the block frequency algorithm, the local graphs are defined in a
/// light-weight way, deferring to the \a BasicBlock or \a MachineBasicBlock
/// graphs for most edges, but getting others from \a LoopData::ExitMap.  The
/// latter only has successor information.
///
/// \a IrreducibleGraph makes this graph explicit.  It's in a form that can use
/// \a GraphTraits (so that \a analyzeIrreducible() can use \a scc_iterator),
/// and it explicitly lists predecessors and successors.  The initialization
/// that relies on \c MachineBasicBlock is defined in the header.
struct IrreducibleGraph {
  using BFIBase = BlockFrequencyInfoImplBase;

  BFIBase &BFI;

  using BlockNode = BFIBase::BlockNode;
  struct IrrNode {
    BlockNode Node;
    SmallVector<const IrrNode *, 4> Succs;

    IrrNode(const BlockNode &Node) : Node(Node) {}

    using iterator = SmallVectorImpl<const IrrNode *>::const_iterator;

    iterator succ_begin() const { return Succs.begin(); }
    iterator succ_end() const { return Succs.end(); }
  };
  BlockNode Start;
  const IrrNode *StartIrr = nullptr;
  SmallVector<IrrNode, 0> Nodes;
  SmallDenseMap<uint32_t, IrrNode *, 4> Lookup;

  /// The position of \p N in \a Nodes, for indexing side tables.
  unsigned getIndex(const IrrNode *N) const { return N - Nodes.data(); }

  /// Construct an explicit graph containing irreducible control flow.
  ///
  /// Construct an explicit graph of the control flow in \c OuterLoop (or the
  /// top-level function, if \c OuterLoop is \c nullptr).  Uses \c
  /// addBlockEdges to add block successors that have not been packaged into
  /// loops.
  ///
  /// \a BlockFrequencyInfoImpl::computeIrreducibleMass() is the only expected
  /// user of this.
  template <class BlockEdgesAdder>
  IrreducibleGraph(BFIBase &BFI, const BFIBase::LoopData *OuterLoop,
                   BlockEdgesAdder addBlockEdges) : BFI(BFI) {
    initialize(OuterLoop, addBlockEdges);
  }

  template <class BlockEdgesAdder>
  void initialize(const BFIBase::LoopData *OuterLoop,
                  BlockEdgesAdder addBlockEdges);
  LLVM_ABI void addNodesInLoop(const BFIBase::LoopData &OuterLoop);
  LLVM_ABI void addNodesInFunction();

  void addNode(const BlockNode &Node) {
    Nodes.emplace_back(Node);
    assert(BFI.Working[Node.Index].getMass().isEmpty() &&
           "mass distributed before the region was packaged");
  }

  LLVM_ABI void indexNodes();
  template <class BlockEdgesAdder>
  void addEdges(const BlockNode &Node, const BFIBase::LoopData *OuterLoop,
                BlockEdgesAdder addBlockEdges);
  LLVM_ABI void addEdge(IrrNode &Irr, const BlockNode &Succ,
                        const BFIBase::LoopData *OuterLoop);
};

template <class BlockEdgesAdder>
void IrreducibleGraph::initialize(const BFIBase::LoopData *OuterLoop,
                                  BlockEdgesAdder addBlockEdges) {
  if (OuterLoop) {
    addNodesInLoop(*OuterLoop);
    for (auto N : OuterLoop->Nodes)
      addEdges(N, OuterLoop, addBlockEdges);
  } else {
    addNodesInFunction();
    for (uint32_t Index = 0; Index < BFI.Working.size(); ++Index)
      addEdges(Index, OuterLoop, addBlockEdges);
  }
  StartIrr = Lookup[Start.Index];
}

template <class BlockEdgesAdder>
void IrreducibleGraph::addEdges(const BlockNode &Node,
                                const BFIBase::LoopData *OuterLoop,
                                BlockEdgesAdder addBlockEdges) {
  auto L = Lookup.find(Node.Index);
  if (L == Lookup.end())
    return;
  IrrNode &Irr = *L->second;
  const auto &Working = BFI.Working[Node.Index];

  if (Working.isAPackage())
    for (const auto &I : Working.Loop->Exits)
      addEdge(Irr, I.first, OuterLoop);
  else
    addBlockEdges(*this, Irr, OuterLoop);
}

} // end namespace bfi_detail

/// Shared implementation for block frequency analysis.
///
/// This is a shared implementation of BlockFrequencyInfo and
/// MachineBlockFrequencyInfo, and calculates the relative frequencies of
/// blocks.
///
/// LoopInfo defines a loop as a "non-trivial" SCC dominated by a single block,
/// which is called the header.  A given loop, L, can have sub-loops, which are
/// loops within the subgraph of L that exclude its header.  (A "trivial" SCC
/// consists of a single block that does not have a self-edge.)
///
/// In addition to loops, this algorithm has limited support for irreducible
/// SCCs, which are SCCs with multiple entry blocks.  Irreducible SCCs are
/// found from CycleInfo before any mass is distributed, and packaged like a
/// loop, with the lowest-RPO member standing for the package.  There is no
/// header to sweep from, so \a solveIrreducibleMass() distributes mass among
/// the members by power iteration instead.
///
/// This algorithm leverages BlockMass and ScaledNumber to maintain precision,
/// separates mass distribution from loop scaling, and dithers to eliminate
/// probability mass loss.
///
/// The implementation is split between BlockFrequencyInfoImpl, which knows the
/// type of graph being modelled (BasicBlock vs. MachineBasicBlock), and
/// BlockFrequencyInfoImplBase, which doesn't.  The base class uses \a
/// BlockNode, a wrapper around a uint32_t.  BlockNode is numbered from 0 in
/// reverse-post order.  This gives two advantages:  it's easy to compare the
/// relative ordering of two nodes, and maps keyed on BlockT can be represented
/// by vectors.
///
/// This algorithm is O(V+E), unless there is irreducible control flow, in
/// which case it's O(V*E) in the worst case.
///
/// These are the main stages:
///
///  0. Reverse post-order traversal (\a initializeRPOT()).
///
///     Run a single post-order traversal and save it (in reverse) in RPOT.
///     All other stages make use of this ordering.  Save a lookup from BlockT
///     to BlockNode (the index into RPOT) in Nodes.
///
///  1. Loop initialization (\a initializeLoops()).
///
///     Translate LoopInfo/MachineLoopInfo into a form suitable for the rest of
///     the algorithm.  In particular, store the immediate members of each loop
///     in reverse post-order.
///
///  2. Calculate mass and scale in loops (\a computeMassInLoops()).
///
///     For each loop (bottom-up), distribute mass through the DAG resulting
///     from ignoring backedges and treating sub-loops as a single pseudo-node.
///     Track the backedge mass distributed to the loop header, and use it to
///     calculate the loop scale (number of loop iterations).  Immediate
///     members that represent sub-loops will already have been visited and
///     packaged into a pseudo-node.
///
///     Distributing mass in a loop is a reverse-post-order traversal through
///     the loop.  Start by assigning full mass to the Loop header.  For each
///     node in the loop:
///
///         - Fetch and categorize the weight distribution for its successors.
///           If this is a packaged-subloop, the weight distribution is stored
///           in \a LoopData::Exits.  Otherwise, fetch it from
///           BranchProbabilityInfo.
///
///         - Each successor is categorized as \a Weight::Local, a local edge
///           within the current loop, \a Weight::Backedge, a backedge to the
///           loop header, or \a Weight::Exit, any successor outside the loop.
///           The weight, the successor, and its category are stored in \a
///           Distribution.  There can be multiple edges to each successor.
///           \a computeIrreducibleMass() has packaged up every irreducible SCC
///           by this point, so no backedge here targets a non-header.
///
///         - Normalize the distribution:  scale weights down so that their sum
///           is 32-bits, and coalesce multiple edges to the same node.
///
///         - Distribute the mass accordingly, dithering to minimize mass loss,
///           as described in \a distributeMass().
///
///     An irreducible SCC is not swept.  \a solveIrreducibleMass() iterates
///     the SCC's internal chain towards its dominant eigenvector and reads the
///     member masses, the exits and the circulating mass off that.
///
///     Finally, calculate the loop scale from the accumulated backedge mass.
///
///  3. Distribute mass in the function (\a computeMassInFunction()).
///
///     Finally, distribute mass through the DAG resulting from packaging all
///     loops in the function.  This uses the same algorithm as distributing
///     mass in a loop, except that there are no exit or backedge edges.
///
///  4. Unpackage loops (\a unwrapLoops()).
///
///     Initialize each block's frequency to a floating point representation of
///     its mass.
///
///     Visit loops top-down, scaling the frequencies of its immediate members
///     by the loop's pseudo-node's frequency.
///
///  5. Convert frequencies to a 64-bit range (\a finalizeMetrics()).
///
///     Using the min and max frequencies as a guide, translate floating point
///     frequencies to an appropriate range in uint64_t.
///
/// It has some known flaws.
///
///   - The model of irreducible control flow is a rough approximation.
///
///     \a solveIrreducibleMass() settles an SCC's internal chain, but the mass
///     entering each entry is unknown until the parent loop is distributed, so
///     it aims at the quasi-stationary vector rather than the true occupancy.
///     To get closer, partially compute mass in the parent loop and stop at
///     the SCC: that gives the correct ratio of entry masses to adjust their
///     relative frequencies with.  Compute mass in the SCC, then continue
///     propagation in the parent.
template <class BT> class BlockFrequencyInfoImpl : BlockFrequencyInfoImplBase {
  using BlockT = typename bfi_detail::TypeMap<BT>::BlockT;
  using FunctionT = typename bfi_detail::TypeMap<BT>::FunctionT;
  using BranchProbabilityInfoT =
      typename bfi_detail::TypeMap<BT>::BranchProbabilityInfoT;
  using CycleInfoT = typename bfi_detail::TypeMap<BT>::CycleInfoT;
  using Successor = GraphTraits<const BlockT *>;
  using Predecessor = GraphTraits<Inverse<const BlockT *>>;

  const BranchProbabilityInfoT *BPI = nullptr;
  const CycleInfoT *CI = nullptr;
  const FunctionT *F = nullptr;

  // All blocks in reverse postorder.
  SmallVector<const BlockT *, 0> RPOT;
  /// Map from block number to number on RPOT/Freqs.
  SmallVector<BlockNode, 0> Nodes;
  unsigned BlockNumberEpoch;

  BlockNode getNode(const BlockT *BB) const {
    assert(BlockNumberEpoch ==
           GraphTraits<const FunctionT *>::getNumberEpoch(F));
    unsigned BlockNumber = GraphTraits<const BlockT *>::getNumber(BB);
    return BlockNumber < Nodes.size() ? Nodes[BlockNumber] : BlockNode();
  }

  const BlockT *getBlock(const BlockNode &Node) const {
    assert(Node.Index < RPOT.size());
    return RPOT[Node.Index];
  }

  /// Save a reverse post-order traversal of all the nodes.
  void initializeRPOT();

  /// Initialize loop data.
  ///
  /// Build up \a Loops using \a LoopInfo.  \a LoopInfo gives us a mapping from
  /// each block to the deepest loop it's in, but we need the inverse.  For each
  /// loop, we store in reverse post-order its "immediate" members, defined as
  /// the header, the headers of immediate sub-loops, and all other blocks in
  /// the loop that are not in sub-loops.
  void initializeLoops();

  /// Propagate to a block's successors.
  ///
  /// In the context of distributing mass through \c OuterLoop, divide the mass
  /// currently assigned to \c Node between its successors.
  void propagateMassToSuccessors(LoopData *OuterLoop, const BlockNode &Node);

  /// Compute mass in a particular loop.
  ///
  /// Assign mass to \c Loop's header, and then for each block in \c Loop in
  /// reverse post-order, distribute mass to its successors.  Only visits nodes
  /// that have not been packaged into sub-loops.
  ///
  /// \pre \a computeMassInLoop() has been called for each subloop of \c Loop,
  /// and \a computeIrreducibleMass() for \c Loop if it contains irreducible
  /// control flow.
  void computeMassInLoop(LoopData &Loop);
  void solveIrreducibleMass(LoopData &Loop);

  /// Collect \c Node's successors, resolved through any package, with weights.
  void getSuccWeights(const BlockNode &Node,
                      SmallVectorImpl<std::pair<BlockNode, uint64_t>> &Out);

  /// Compute mass in (and package up) irreducible SCCs.
  ///
  /// Find the irreducible SCCs in \c OuterLoop, add them to \a Loops (in front
  /// of \c Insert), and call \a computeMassInLoop() on each of them.
  ///
  /// If \c OuterLoop is \c nullptr, it refers to the top-level function.
  ///
  /// \pre \a computeMassInLoop() has been called for each subloop of \c
  /// OuterLoop.
  /// \pre \c OuterLoop has irreducible SCCs.
  void computeIrreducibleMass(LoopData *OuterLoop,
                              LoopList::iterator Insert);

  /// Compute mass in all loops.
  ///
  /// For each loop bottom-up, call \a computeMassInLoop(), packaging
  /// irreducible SCCs first via \a computeIrreducibleMass() where \a
  /// initializeLoops() found them.
  void computeMassInLoops();

  /// Compute mass in the top-level function.
  ///
  /// Package up any top-level irreducible SCCs, assign mass to the entry
  /// block, and then for each block in reverse post-order, distribute mass to
  /// its successors.  Skips nodes that have been packaged into loops.
  ///
  /// \pre \a computeMassInLoops() has been called.
  void computeMassInFunction();

  std::string getBlockName(const BlockNode &Node) const override {
    return bfi_detail::getBlockName(getBlock(Node));
  }

public:
  BlockFrequencyInfoImpl() = default;

  const FunctionT *getFunction() const { return F; }

  void calculate(const FunctionT &F, const BranchProbabilityInfoT &BPI,
                 const CycleInfoT &CI);

  using BlockFrequencyInfoImplBase::getEntryFreq;

  BlockFrequency getBlockFreq(const BlockT *BB) const {
    return BlockFrequencyInfoImplBase::getBlockFreq(getNode(BB));
  }

  std::optional<uint64_t> getBlockProfileCount(const Function &F,
                                               const BlockT *BB) const {
    return BlockFrequencyInfoImplBase::getBlockProfileCount(F, getNode(BB));
  }

  std::optional<uint64_t> getProfileCountFromFreq(const Function &F,
                                                  BlockFrequency Freq) const {
    return BlockFrequencyInfoImplBase::getProfileCountFromFreq(F, Freq);
  }

  bool isIrrLoopHeader(const BlockT *BB) {
    return BlockFrequencyInfoImplBase::isIrrLoopHeader(getNode(BB));
  }

  void setBlockFreq(const BlockT *BB, BlockFrequency Freq);

  Scaled64 getFloatingBlockFreq(const BlockT *BB) const {
    return BlockFrequencyInfoImplBase::getFloatingBlockFreq(getNode(BB));
  }

  const BranchProbabilityInfoT &getBPI() const { return *BPI; }

  /// Print the frequencies for the current function.
  ///
  /// Prints the frequencies for the blocks in the current function.
  ///
  /// Blocks are printed in the natural iteration order of the function, rather
  /// than reverse post-order.  This provides two advantages:  writing -analyze
  /// tests is easier (since blocks come out in source order), and even
  /// unreachable blocks are printed.
  ///
  /// \a BlockFrequencyInfoImplBase::print() only knows reverse post-order, so
  /// we need to override it here.
  raw_ostream &print(raw_ostream &OS) const override;

  using BlockFrequencyInfoImplBase::dump;

  void verifyMatch(BlockFrequencyInfoImpl<BT> &Other) const;
};

template <class BT>
void BlockFrequencyInfoImpl<BT>::calculate(const FunctionT &F,
                                           const BranchProbabilityInfoT &BPI,
                                           const CycleInfoT &CI) {
  // Save the parameters.
  this->BPI = &BPI;
  this->CI = &CI;
  this->F = &F;

  // Clean up left-over data structures.
  BlockFrequencyInfoImplBase::clear();
  RPOT.clear();
  Nodes.clear();

  // Mass flows over a DAG: loops are packaged into pseudo-nodes, and backedges
  // accumulate as loop mass instead of being followed.

  // Number blocks in reverse post-order; BlockNode comparisons use it.
  initializeRPOT();
  // Group blocks into the loops BFI represents, marking irreducible regions.
  initializeLoops();

  // Deepest loop first, so each is packaged before its parent needs it.
  computeMassInLoops();
  computeMassInFunction();
  // Unpackage, scaling members by the loop's iterations and package mass.
  unwrapLoops();
  finalizeMetrics();

  if (this->CheckUnknownBlockQueries) {
    // To detect BFI queries for unknown blocks, add entries for unreachable
    // blocks, if any. This is to distinguish between known/existing unreachable
    // blocks and unknown blocks.
    for (const BlockT &BB : F)
      if (!getNode(&BB).isValid())
        setBlockFreq(&BB, BlockFrequency());
  }

  RPOT.clear();
}

template <class BT>
void BlockFrequencyInfoImpl<BT>::setBlockFreq(const BlockT *BB,
                                              BlockFrequency Freq) {
  assert(BlockNumberEpoch == GraphTraits<const FunctionT *>::getNumberEpoch(F));
  unsigned BlockNumber = GraphTraits<const BlockT *>::getNumber(BB);
  if (Nodes.size() <= BlockNumber)
    Nodes.resize(GraphTraits<const FunctionT *>::getMaxNumber(F));
  BlockNode &Node = Nodes[BlockNumber];
  if (!Node.isValid()) {
    // If BB is a newly added block after BFI is done, we need to create a new
    // BlockNode for it assigned with a new index. The index can be determined
    // by the size of Freqs.
    Node = BlockNode(Freqs.size());
    Freqs.emplace_back();
  }
  BlockFrequencyInfoImplBase::setBlockFreq(Node, Freq);
}

template <class BT> void BlockFrequencyInfoImpl<BT>::initializeRPOT() {
  const BlockT *Entry = &F->front();
  RPOT.reserve(F->size());
  for (const BlockT *BB : post_order(Entry))
    RPOT.emplace_back(BB);
  std::reverse(RPOT.begin(), RPOT.end());

  assert(RPOT.size() - 1 <= BlockNode::getMaxIndex() &&
         "More nodes in function than Block Frequency Info supports");

  Nodes.resize(GraphTraits<const FunctionT *>::getMaxNumber(F));
  BlockNumberEpoch = GraphTraits<const FunctionT *>::getNumberEpoch(F);
  for (auto [Idx, Block] : enumerate(RPOT)) {
    BlockNode Node = BlockNode(Idx);
    Nodes[GraphTraits<const BlockT *>::getNumber(Block)] = Node;
  }

  Working.reserve(RPOT.size());
  for (size_t Index = 0; Index < RPOT.size(); ++Index)
    Working.emplace_back(Index);
  Freqs.resize(RPOT.size());
}

template <class BT> void BlockFrequencyInfoImpl<BT>::initializeLoops() {
  // Whether \p C describes a loop for BFI. An entry of a cycle an edge
  // re-enters heads a loop the forest does not represent, because the cycle
  // absorbed it; which entry that is depends on the order the search found
  // them in. Represent none of them, so that equal entries stay equal, and
  // leave the region to the packaging computeIrreducibleMass does.
  auto hasLoop = [&](CycleRef C) {
    if (!CI->isReducible(C))
      return false;
    for (CycleRef A = CI->getParentCycle(C); A; A = CI->getParentCycle(A))
      if (!CI->isReducible(A) && CI->isEntry(A, CI->getHeader(C)))
        return false;
    return true;
  };

  // Visit loops top down and assign them an index.
  // Breadth-first: Q keeps every visited cycle and Next walks it.
  SmallVector<std::pair<CycleRef, LoopData *>, 16> Q;
  for (CycleRef C : CI->toplevel_cycles())
    Q.emplace_back(C, nullptr);
  if (Q.empty())
    return; // Early exit if there are no cycles.
  for (size_t Next = 0; Next != Q.size();) {
    CycleRef Cycle = Q[Next].first;
    LoopData *Parent = Q[Next].second;
    ++Next;

    if (hasLoop(Cycle)) {
      BlockNode Header = getNode(CI->getHeader(Cycle));
      Parent = &addLoop(Parent, Header);
      Working[Header.Index].Loop = Parent;
    } else if (!CI->isReducible(Cycle)) {
      // No LoopData yet; ask computeIrreducibleMass to package the SCC
      // that contains this cycle.
      if (Parent)
        Parent->ContainsIrreducible = true;
      else
        TopContainsIrreducible = true;
    }

    for (CycleRef C : CI->children(Cycle))
      Q.emplace_back(C, Parent);
  }

  // Visit nodes in reverse post-order and add them to their deepest containing
  // loop.
  for (size_t Index = 0; Index < RPOT.size(); ++Index) {
    // Loop headers have already been mostly mapped.
    if (Working[Index].isLoopHeader()) {
      LoopData *ContainingLoop = Working[Index].getContainingLoop();
      if (ContainingLoop)
        ContainingLoop->Nodes.push_back(Index);
      continue;
    }

    CycleRef Cycle = CI->getCycle(RPOT[Index]);
    while (Cycle && !hasLoop(Cycle))
      Cycle = CI->getParentCycle(Cycle);
    if (!Cycle)
      continue;

    // Add this node to its containing loop's member list.
    BlockNode Header = getNode(CI->getHeader(Cycle));
    assert(Header.isValid());
    const auto &HeaderData = Working[Header.Index];
    assert(HeaderData.isLoopHeader());

    Working[Index].Loop = HeaderData.Loop;
    HeaderData.Loop->Nodes.push_back(Index);
  }
}

template <class BT> void BlockFrequencyInfoImpl<BT>::computeMassInLoops() {
  // Visit loops with the deepest first, and the top-level loops last.
  // computeIrreducibleMass inserts each new loop immediately after *L.
  for (auto L = Loops.end(), B = Loops.begin(); L != B;) {
    --L;
    if (L->ContainsIrreducible)
      computeIrreducibleMass(&*L, std::next(L));
    computeMassInLoop(*L);
  }
}

template <class BT>
void BlockFrequencyInfoImpl<BT>::computeMassInLoop(LoopData &Loop) {
  if (Loop.isIrreducible()) {
    solveIrreducibleMass(Loop);
  } else {
    Working[Loop.getHeader().Index].getMass() = BlockMass::getFull();
    propagateMassToSuccessors(&Loop, Loop.getHeader());
    for (const BlockNode &M : Loop.members())
      propagateMassToSuccessors(&Loop, M);
  }

  computeLoopScale(Loop);
  packageLoop(Loop);
}

template <class BT>
void BlockFrequencyInfoImpl<BT>::getSuccWeights(
    const BlockNode &Node,
    SmallVectorImpl<std::pair<BlockNode, uint64_t>> &Out) {
  Out.clear();
  if (auto *L = Working[Node.Index].getPackagedLoop()) {
    for (const auto &E : L->Exits)
      Out.emplace_back(Working[E.first.Index].getResolvedNode(),
                       E.second.getMass());
    return;
  }
  const BlockT *BB = getBlock(Node);
  for (auto It : enumerate(children<const BlockT *>(BB))) {
    BlockNode Succ = getNode(It.value());
    if (!Succ.isValid())
      continue;
    uint64_t W =
        getWeightFromBranchProb(BPI->getEdgeProbability(BB, It.index()));
    Out.emplace_back(Working[Succ.Index].getResolvedNode(),
                     std::max<uint64_t>(1, W));
  }
}

// Distribute an irreducible SCC's mass among its members, and record the
// exits and circulating mass computeLoopScale() needs. For the transition
// matrix restricted to SCC members, use power iteration to find an approximate
// solution.
template <class BT>
void BlockFrequencyInfoImpl<BT>::solveIrreducibleMass(LoopData &Loop) {
  const size_t N = Loop.Nodes.size();
  // Intra-SCC edges (src, dst) and exit edges (src, target), both in src order.
  SmallVector<std::tuple<uint32_t, uint32_t, Scaled64>> P;
  SmallVector<std::tuple<uint32_t, BlockNode, Scaled64>> Ex;
  SmallVector<std::pair<BlockNode, uint64_t>, 8> Succs;
  for (size_t I = 0; I != N; ++I) {
    getSuccWeights(Loop.Nodes[I], Succs);
    uint64_t Total = llvm::sum_of(llvm::make_second_range(Succs));
    if (!Total)
      continue;
    Scaled64 InvTotal = Scaled64::getInverse(Total);
    for (const auto &S : Succs) {
      Scaled64 Pr = Scaled64(S.second, 0) * InvTotal;
      // createIrreducibleLoop sorted Nodes, so a member's position in the
      // matrix is where it lands in that list.
      auto It = llvm::lower_bound(Loop.Nodes, S.first);
      if (It != Loop.Nodes.end() && *It == S.first)
        P.emplace_back(I, It - Loop.Nodes.begin(), Pr);
      else
        Ex.emplace_back(I, S.first, Pr);
    }
  }

  // irr_loop_header_weight is a measured block frequency, so pin the members
  // that carry one and let the rest settle around them.  Weights that are all
  // zero anchor no scale, so start from a uniform split instead.
  SmallVector<Scaled64> F(N), G(N);
  SmallVector<bool> Pinned(N, false);
  Scaled64 Sum;
  for (size_t I = 0; I != N; ++I)
    if (auto W = getBlock(Loop.Nodes[I])->getIrrLoopHeaderWeight()) {
      F[I] = Scaled64(*W, 0);
      Pinned[I] = true;
      Sum += F[I];
    }
  if (Sum.isZero()) {
    Pinned.assign(N, false);
    F.assign(N, Scaled64::getInverse(N));
    Sum = llvm::sum_of(F, Scaled64::getZero());
  }

  // A backstop, not a convergence criterion: a periodic SCC never settles.
  const unsigned MaxIterations = 16;
  // Mass leaks out of the SCC, so F decays geometrically.  Sum tracks the
  // decay; Ratio divides it out so Delta compares directions, not sizes.
  for (unsigned It = 0; It != MaxIterations; ++It) {
    G.assign(N, Scaled64::getZero());
    for (auto [I, J, Pr] : P)
      G[J] += F[I] * Pr;
    Scaled64 New;
    for (size_t I = 0; I != N; ++I) {
      if (Pinned[I])
        G[I] = F[I];
      New += G[I];
    }
    if (New.isZero())
      break; // nothing circulates; keep the uniform split
    Scaled64 Ratio = New / Sum;
    Scaled64 Delta;
    for (size_t I = 0; I != N; ++I) {
      Scaled64 Was = Ratio * F[I];
      Delta += G[I] >= Was ? G[I] - Was : Was - G[I];
      F[I] = G[I];
    }
    Sum = New;
    if (Delta < New * Scaled64(1, -32))
      break;
  }

  if (!Sum.isZero())
    for (auto &X : F)
      X = X / Sum;

  for (size_t I = 0; I != N; ++I)
    Working[Loop.Nodes[I].Index].getMass() = BlockMass(F[I].scale(UINT64_MAX));

  BlockMass TotalExit;
  for (auto [I, Succ, Pr] : Ex) {
    uint64_t M = (F[I] * Pr).scale(UINT64_MAX);
    Loop.Exits.emplace_back(Succ, BlockMass(M));
    TotalExit += BlockMass(M);
  }
  Loop.BackedgeMass = BlockMass::getFull() - TotalExit;
}

template <class BT> void BlockFrequencyInfoImpl<BT>::computeMassInFunction() {
  if (TopContainsIrreducible)
    computeIrreducibleMass(nullptr, Loops.begin());

  assert(!Working.empty() && "no blocks in function");
  assert(!Working[0].isLoopHeader() && "entry block is a loop header");

  Working[0].getMass() = BlockMass::getFull();
  for (size_t i = 0, n = RPOT.size(); i != n; ++i) {
    // Check for nodes that have been packaged.
    if (Working[i].isPackaged())
      continue;

    propagateMassToSuccessors(nullptr, BlockNode(i));
  }
}

template <class BT>
void BlockFrequencyInfoImpl<BT>::computeIrreducibleMass(
    LoopData *OuterLoop, LoopList::iterator Insert) {
  using namespace bfi_detail;

  auto addBlockEdges = [&](IrreducibleGraph &G, IrreducibleGraph::IrrNode &Irr,
                           const LoopData *OuterLoop) {
    const BlockT *BB = RPOT[Irr.Node.Index];
    for (const auto *Succ : children<const BlockT *>(BB))
      G.addEdge(Irr, getNode(Succ), OuterLoop);
  };
  IrreducibleGraph G(*this, OuterLoop, addBlockEdges);

  for (auto &L : analyzeIrreducible(G, OuterLoop, Insert))
    computeMassInLoop(L);

  if (!OuterLoop)
    return;

  // Drop the nodes the new packages absorbed.
  assert(OuterLoop->Exits.empty() && "unexpected exits before distribution");
  assert(OuterLoop->BackedgeMass.isEmpty() &&
         "unexpected backedge mass before distribution");
  auto O = OuterLoop->Nodes.begin() + 1;
  for (auto I = O, E = OuterLoop->Nodes.end(); I != E; ++I)
    if (!Working[I->Index].isPackaged())
      *O++ = *I;
  OuterLoop->Nodes.erase(O, OuterLoop->Nodes.end());
}

// A helper function that converts a branch probability into weight.
inline uint32_t getWeightFromBranchProb(const BranchProbability Prob) {
  return Prob.getNumerator();
}

template <class BT>
void BlockFrequencyInfoImpl<BT>::propagateMassToSuccessors(
    LoopData *OuterLoop, const BlockNode &Node) {
  // Calculate probability for successors.
  Distribution Dist;
  if (auto *Loop = Working[Node.Index].getPackagedLoop()) {
    assert(Loop != OuterLoop && "Cannot propagate mass in a packaged loop");
    addLoopSuccessorsToDist(OuterLoop, *Loop, Dist);
  } else {
    const BlockT *BB = getBlock(Node);
    for (auto It : enumerate(children<const BlockT *>(BB)))
      addToDist(
          Dist, OuterLoop, Node, getNode(It.value()),
          getWeightFromBranchProb(BPI->getEdgeProbability(BB, It.index())));
  }

  // Distribute mass to successors, saving exit and backedge data in the
  // loop header.
  distributeMass(Node, OuterLoop, Dist);
}

template <class BT>
raw_ostream &BlockFrequencyInfoImpl<BT>::print(raw_ostream &OS) const {
  if (!F)
    return OS;
  OS << "block-frequency-info: " << F->getName() << "\n";
  for (const BlockT &BB : *F) {
    OS << " - " << bfi_detail::getBlockName(&BB) << ": float = ";
    getFloatingBlockFreq(&BB).print(OS, 5)
        << ", int = " << getBlockFreq(&BB).getFrequency();
    if (std::optional<uint64_t> ProfileCount =
        BlockFrequencyInfoImplBase::getBlockProfileCount(
            F->getFunction(), getNode(&BB)))
      OS << ", count = " << *ProfileCount;
    if (std::optional<uint64_t> IrrLoopHeaderWeight =
            BB.getIrrLoopHeaderWeight())
      OS << ", irr_loop_header_weight = " << *IrrLoopHeaderWeight;
    OS << "\n";
  }

  // Add an extra newline for readability.
  OS << "\n";
  return OS;
}

template <class BT>
void BlockFrequencyInfoImpl<BT>::verifyMatch(
    BlockFrequencyInfoImpl<BT> &Other) const {
  bool Match = true;
  // Gather blocks for numbers so that we can print names and determine whether
  // they still exist.
  SmallVector<const BlockT *> Blocks;
  Blocks.resize(GraphTraits<const FunctionT *>::getMaxNumber(F));
  for (const auto &BB : *F)
    Blocks[GraphTraits<const BlockT *>::getNumber(&BB)] = &BB;

  size_t MinSize = std::min(Nodes.size(), Other.Nodes.size());
  for (size_t i = 0; i < MinSize; ++i) {
    if (!Blocks[i])
      continue; // Block got deleted in the mean time, ignore.
    if (Nodes[i].isValid() != Other.Nodes[i].isValid()) {
      Match = false;
      dbgs() << "Block " << bfi_detail::getBlockName(Blocks[i])
             << " existence mismatch.\n";
    } else if (Nodes[i].isValid()) {
      const auto &Freq = Freqs[Nodes[i].Index];
      const auto &OtherFreq = Other.Freqs[Other.Nodes[i].Index];
      if (Freq.Integer != OtherFreq.Integer) {
        Match = false;
        dbgs() << "Freq mismatch: " << bfi_detail::getBlockName(Blocks[i])
               << " " << Freq.Integer << " vs " << OtherFreq.Integer << "\n";
      }
    }
  }
  // Block with higher numbers must not exist in either state.
  for (size_t i = MinSize; i < Nodes.size(); ++i) {
    if (Nodes[i].isValid()) {
      Match = false;
      dbgs() << "Block " << bfi_detail::getBlockName(Blocks[i])
             << " existence mismatch.\n";
    }
  }
  for (size_t i = MinSize; i < Other.Nodes.size(); ++i) {
    if (Other.Nodes[i].isValid()) {
      Match = false;
      dbgs() << "Block " << bfi_detail::getBlockName(Blocks[i])
             << " existence mismatch.\n";
    }
  }

  if (!Match) {
    dbgs() << "This\n";
    print(dbgs());
    dbgs() << "Other\n";
    Other.print(dbgs());
  }
  assert(Match && "BFI mismatch");
}

} // end namespace llvm


#endif // LLVM_ANALYSIS_BLOCKFREQUENCYINFOIMPL_H
